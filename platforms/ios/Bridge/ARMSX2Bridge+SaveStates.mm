// ARMSX2Bridge+SaveStates.mm — save states, boot restore and memory card backups
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2BridgeInternal.h"

#include "Config.h"
#include "VMManager.h"
#include "CDVD/CDVD.h"
#include "SIO/Memcard/MemoryCardFile.h"
#include "SIO/Sio.h"
#include "GameList.h"
#include "pcsx2/Host.h"
#include "pcsx2/INISettingsInterface.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/ZipHelpers.h"
#include "common/Error.h"

#include "IOSRuntime.h"
#include "IconsFontAwesome.h"

#include "fmt/format.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <utility>

// Why a save or load failed: keys of Localizable.xcstrings.
static NSString* const kMemoryCardBusy = @"The game is still using the memory card. Play on for a few seconds and try again.";
static NSString* const kNoFreeSpace = @"Check that the device has free space, then try again.";
static NSString* const kUnusableState = @"This saved state is damaged or from another version of ARMSX2.";

// The Auto-save before the newest: the core keeps it as that one's .backup.
static constexpr s32 kOlderAutoSaveSlot = VMManager::SAVESTATE_SLOT_AUTOSAVE - 1;

static std::string ARMSX2SaveStatePath(const std::string& serial, u32 crc, s32 slot)
{
    if (slot == kOlderAutoSaveSlot)
        return VMManager::GetSaveStateFileName(serial.c_str(), crc, VMManager::SAVESTATE_SLOT_AUTOSAVE) + ".backup";
    return VMManager::GetSaveStateFileName(serial.c_str(), crc, slot);
}

// A queued task can outlive the game that asked for it and must not touch another game's slots.
static bool ARMSX2SaveStateIdentityMatches(const std::string& serial, u32 crc)
{
    std::string currentSerial;
    u32 currentCRC = 0;
    return ARMSX2GetCurrentSaveStateIdentity(&currentSerial, &currentCRC) &&
        currentSerial == serial && currentCRC == crc;
}

/// Identifies one file on disk, so an undo only touches the file it recorded.
static NSString* ARMSX2FileToken(const std::string& path)
{
    struct stat info{};
    if (path.empty() || stat(path.c_str(), &info) != 0)
        return nil;
    return [NSString stringWithFormat:@"%llu:%ld.%ld", static_cast<unsigned long long>(info.st_ino),
        static_cast<long>(info.st_mtimespec.tv_sec), static_cast<long>(info.st_mtimespec.tv_nsec)];
}

/// Puts a held state back if its slot is still empty. Never replaces a file.
static bool ARMSX2RestoreHeldSaveState(const std::string& path)
{
    bool restored = true;
    for (const std::string& file : {path, path + ".backup"})
    {
        const std::string held = ARMSX2HeldPath(file);
        if (FileSystem::FileExists(held.c_str()))
            restored = renamex_np(held.c_str(), file.c_str(), RENAME_EXCL) == 0 && restored;
    }
    return restored;
}

// The core moves the old state to .backup right before the new one takes its place, so the slot is
// empty only if the app ended between the two. RENAME_EXCL never replaces a file that is there after all.
static void ARMSX2RestoreSaveStateBackup(const std::string& path)
{
    const std::string backup = path + ".backup";
    if (path.empty() || FileSystem::FileExists(path.c_str()) || !FileSystem::FileExists(backup.c_str()))
        return;
    const bool restored = renamex_np(backup.c_str(), path.c_str(), RENAME_EXCL) == 0;
    NSLog(@"[ARMSX2 iOS SaveState] backup restore path=%@ result=%d",
          ARMSX2NSStringFromStdString(path), restored ? 1 : 0);
}

/// The core loads over the running game first and often misses damage. libzip finds it, but only
/// once an entry is read to its end.
static bool ARMSX2SaveStateIsIntact(const std::string& path)
{
    zip_error_t ze = {};
    auto zf = zip_open_managed(path.c_str(), ZIP_RDONLY, &ze);
    std::vector<u8> buffer(1024 * 1024);
    const zip_int64_t entries = zf ? zip_get_num_entries(zf.get(), 0) : 0;
    for (zip_int64_t i = 0; i < entries; i++)
    {
        auto entry = zip_fopen_index_managed(zf.get(), i, 0);
        zip_int64_t read = -1;
        while (entry && (read = zip_fread(entry.get(), buffer.data(), buffer.size())) > 0) {}
        if (read < 0)
            return false;
    }
    return entries > 0;
}

static NSData* ARMSX2ReadSaveStatePreviewPNG(const std::string& path)
{
    static const zip_uint64_t kMaxPreviewBytes = 8 * 1024 * 1024;

    if (path.empty())
        return nil;

    zip_error_t ze = {};
    auto zf = zip_open_managed(path.c_str(), ZIP_RDONLY, &ze);
    if (!zf)
        return nil;

    auto zff = zip_fopen_managed(zf.get(), "Screenshot.png", 0);
    if (!zff)
        return nil;

    std::optional<std::vector<u8>> data = ReadBinaryFileInZip(zff.get());
    if (!data.has_value() || data->empty() || data->size() > kMaxPreviewBytes)
        return nil;

    return [NSData dataWithBytes:data->data() length:data->size()];
}

static NSString* ARMSX2SanitizedBackupPathComponent(NSString* value)
{
    if (value.length == 0)
        return @"unknown";

    NSMutableString* sanitized = [NSMutableString stringWithCapacity:value.length];
    NSCharacterSet* invalid = [NSCharacterSet characterSetWithCharactersInString:@"/\\:?%*|\"<> "];
    for (NSUInteger i = 0; i < value.length; i++) {
        const unichar ch = [value characterAtIndex:i];
        [sanitized appendString:[invalid characterIsMember:ch] ? @"_" : [NSString stringWithCharacters:&ch length:1]];
    }

    return sanitized.length > 0 ? sanitized : @"unknown";
}

static NSString* ARMSX2MemcardBackupRoot()
{
    const std::string root = Path::Combine(EmuFolders::DataRoot, "memcard-state-backups");
    return ARMSX2NSStringFromStdString(root);
}

static void ARMSX2PruneOldMemcardBackups(NSString* backupRoot, NSUInteger keepCount)
{
    if (backupRoot.length == 0 || keepCount == 0)
        return;

    NSFileManager* fm = [NSFileManager defaultManager];
    NSArray<NSURL*>* entries = [fm contentsOfDirectoryAtURL:[NSURL fileURLWithPath:backupRoot]
                                includingPropertiesForKeys:@[NSURLContentModificationDateKey]
                                                   options:NSDirectoryEnumerationSkipsHiddenFiles
                                                     error:nil];
    if (entries.count <= keepCount)
        return;

    NSArray<NSURL*>* sorted = [entries sortedArrayUsingComparator:^NSComparisonResult(NSURL* lhs, NSURL* rhs) {
        NSDate* leftDate = nil;
        NSDate* rightDate = nil;
        [lhs getResourceValue:&leftDate forKey:NSURLContentModificationDateKey error:nil];
        [rhs getResourceValue:&rightDate forKey:NSURLContentModificationDateKey error:nil];
        NSDate* lhsDate = leftDate ?: [NSDate distantPast];
        NSDate* rhsDate = rightDate ?: [NSDate distantPast];
        return [rhsDate compare:lhsDate];
    }];

    for (NSUInteger i = keepCount; i < sorted.count; i++) {
        NSError* error = nil;
        if (![fm removeItemAtURL:sorted[i] error:&error]) {
            NSLog(@"[ARMSX2 iOS SaveState] memcard backup prune failed path=%@ error=%@",
                  sorted[i].path, error.localizedDescription ?: @"unknown");
        }
    }
}

static NSInteger ARMSX2BackupAssignedMemoryCards(const char* reason, s32 stateSlot, const std::string& serial, u32 crc)
{
    NSString* backupRoot = ARMSX2MemcardBackupRoot();
    if (backupRoot.length == 0)
        return 0;

    NSFileManager* fm = [NSFileManager defaultManager];
    NSError* mkdirError = nil;
    if (![fm createDirectoryAtPath:backupRoot withIntermediateDirectories:YES attributes:nil error:&mkdirError]) {
        NSLog(@"[ARMSX2 iOS SaveState] memcard backup root failed path=%@ error=%@",
              backupRoot, mkdirError.localizedDescription ?: @"unknown");
        return 0;
    }

    NSString* safeSerial = ARMSX2SanitizedBackupPathComponent(ARMSX2NSStringFromStdString(serial));
    const long long timestamp = static_cast<long long>(llround([[NSDate date] timeIntervalSince1970] * 1000.0));
    NSString* backupDirName = [NSString stringWithFormat:@"%lld-%@-%08X-slot%02d-%s",
                                                        timestamp, safeSerial, crc, stateSlot, reason ? reason : "state"];
    NSString* backupDir = [backupRoot stringByAppendingPathComponent:backupDirName];
    if (![fm createDirectoryAtPath:backupDir withIntermediateDirectories:YES attributes:nil error:&mkdirError]) {
        NSLog(@"[ARMSX2 iOS SaveState] memcard backup directory failed path=%@ error=%@",
              backupDir, mkdirError.localizedDescription ?: @"unknown");
        return 0;
    }

    NSInteger copied = 0;
    constexpr size_t numMemoryCardSlots = sizeof(EmuConfig.Mcd) / sizeof(EmuConfig.Mcd[0]);
    for (size_t i = 0; i < numMemoryCardSlots; i++) {
        if (!EmuConfig.Mcd[i].Enabled || EmuConfig.Mcd[i].Filename.empty())
            continue;

        const std::string source = EmuConfig.FullpathToMcd(static_cast<uint>(i));
        NSString* sourcePath = ARMSX2NSStringFromStdString(source);
        BOOL isDirectory = NO;
        if (sourcePath.length == 0 || ![fm fileExistsAtPath:sourcePath isDirectory:&isDirectory])
            continue;

        NSString* sourceName = ARMSX2SanitizedBackupPathComponent(sourcePath.lastPathComponent);
        NSString* targetName = [NSString stringWithFormat:@"slot%zu-%@", i + 1, sourceName];
        NSString* targetPath = [backupDir stringByAppendingPathComponent:targetName];
        NSError* copyError = nil;
        if ([fm copyItemAtPath:sourcePath toPath:targetPath error:&copyError])
            copied++;
        else
            NSLog(@"[ARMSX2 iOS SaveState] memcard backup failed slot=%zu source=%@ error=%@",
                  i + 1, sourcePath, copyError.localizedDescription ?: @"unknown");
    }

    if (copied == 0) {
        [fm removeItemAtPath:backupDir error:nil];
    } else {
        ARMSX2PruneOldMemcardBackups(backupRoot, 6);
        NSLog(@"[ARMSX2 iOS SaveState] memcard backup complete reason=%s slot=%d copied=%ld dir=%@",
              reason ? reason : "state", stateSlot, static_cast<long>(copied), backupDir);
    }

    return copied;
}

static bool ARMSX2FlushNVRAMAndMemoryCards(const char* reason)
{
    cdvdSaveNVRAM();

    if (!VMManager::HasValidVM())
        return true;

    if (MemcardBusy::IsBusy()) {
        NSLog(@"[ARMSX2Bridge] Save-state flush blocked reason=%s memoryCardBusy=1",
              reason ? reason : "unknown");
        return false;
    }

    FileMcd_EmuClose();
    FileMcd_EmuOpen();
    return true;
}

static std::optional<s32> ARMSX2LatestSaveStateSlot(const std::string& serial, u32 crc)
{
    std::optional<s32> latestSlot;
    timespec latestTime{};
    // Include shared autosave/resume files as well as numbered slots, never
    // another game's state or a .backup. No screenshots are decoded.
    for (s32 slot = VMManager::SAVESTATE_SLOT_AUTOSAVE; slot <= VMManager::NUM_SAVE_STATE_SLOTS; ++slot)
    {
        const std::string path = VMManager::GetSaveStateFileName(serial.c_str(), crc, slot);
        struct stat info{};
        if (path.empty() || !FileSystem::StatFile(path.c_str(), &info) ||
            !S_ISREG(info.st_mode) || info.st_size == 0)
            continue;

        const timespec modified = info.st_mtimespec;
        if (!latestSlot || modified.tv_sec > latestTime.tv_sec ||
            (modified.tv_sec == latestTime.tv_sec && modified.tv_nsec >= latestTime.tv_nsec))
        {
            latestSlot = slot;
            latestTime = modified;
        }
    }
    return latestSlot;
}

static std::atomic<bool> s_saveStateLoadedSinceBoot{false};

// The state picked for the next boot, if any; every boot request sets it, so none outlives its boot.
static std::mutex s_bootSaveStateMutex;
static std::string s_bootSaveState;

void ARMSX2SetBootSaveState(std::string path)
{
    const std::lock_guard<std::mutex> lock(s_bootSaveStateMutex);
    s_bootSaveState = std::move(path);
}

static std::string ARMSX2TakeBootSaveState()
{
    const std::lock_guard<std::mutex> lock(s_bootSaveStateMutex);
    return std::exchange(s_bootSaveState, std::string());
}

void ARMSX2IOSCompleteGameBoot(const std::string& game, bool loadLastSaveState)
{
    s_saveStateLoadedSinceBoot = false;
    const std::string picked = ARMSX2TakeBootSaveState();
    if (game.empty() || !ARMSX2HasBaseSettings())
        return; // BIOS-only boot must not replace the remembered game.

    Host::SetBaseStringSettingValue("ARMSX2iOS/Boot", "LastGame", game.c_str());
    Host::CommitBaseSettingChanges();

    std::string serial;
    u32 crc = 0;
    if (!ARMSX2GetCurrentSaveStateIdentity(&serial, &crc))
        return;

    // A slot whose newer state did not get into its place (the app was killed) has only its .backup.
    // Nothing writes before the first Execute(), so this is the one safe point to put it back.
    VMManager::WaitForSaveStateFlush();
    for (s32 slot = VMManager::SAVESTATE_SLOT_AUTOSAVE; slot <= VMManager::NUM_SAVE_STATE_SLOTS; ++slot)
    {
        const std::string path = VMManager::GetSaveStateFileName(serial.c_str(), crc, slot);
        // A delete whose undo was cut short by a crash is kept, not finished.
        if (!FileSystem::FileExists(path.c_str()))
            ARMSX2RestoreHeldSaveState(path);
        ARMSX2RestoreSaveStateBackup(path);
    }

    if (picked.empty() && (!loadLastSaveState || !Host::GetBaseBoolSettingValue(
            "ARMSX2iOS/Boot", "AutomaticLoadLastSaveState", false)))
        return;

    std::string path = picked;
    s32 slot = 0;
    if (picked.empty())
    {
        const auto latest = ARMSX2LatestSaveStateSlot(serial, crc);
        if (!latest)
            return;
        slot = *latest;
        path = VMManager::GetSaveStateFileName(serial.c_str(), crc, slot);
    }
    else if (!Path::GetFileName(picked).starts_with(fmt::format("{} ({:08X}).", serial, crc)))
    {
        Host::AddIconOSDMessage("AutomaticLoadState", ICON_FA_FOLDER_OPEN,
            "This save state is from another version of the game. Starting normally.", Host::OSD_QUICK_DURATION);
        return;
    }

    if (ARMSX2RetroAchievementsHardcoreActive())
    {
        Host::AddIconOSDMessage("AutomaticLoadState", ICON_FA_FOLDER_OPEN,
            picked.empty() ? "Automatic state load skipped: RetroAchievements Hardcore Mode is active." :
                             "Save state not loaded: RetroAchievements Hardcore Mode is active.",
            Host::OSD_QUICK_DURATION);
        return;
    }

    if (!ARMSX2FlushNVRAMAndMemoryCards("automatic-state-load"))
        return;
    ARMSX2BackupAssignedMemoryCards(picked.empty() ? "automatic-state-load" : "boot-state-load", slot, serial, crc);
    Error error;
    // A refused state leaves the VM as it booted and a broken one resets it, so the game starts normally.
    // Run here on the CPU thread, before the first VMManager::Execute().
    const bool loaded = ARMSX2SaveStateIsIntact(path) && VMManager::LoadState(path.c_str(), &error);
    s_saveStateLoadedSinceBoot = loaded;
    Host::AddIconOSDMessage("AutomaticLoadState", ICON_FA_FOLDER_OPEN,
        picked.empty() ? (loaded ? "Loaded last saved state." : "Could not load the last saved state. Starting normally.") :
                         (loaded ? "Loaded the save state." : "Could not load the save state. Starting normally."),
        Host::OSD_QUICK_DURATION);
}

@implementation ARMSX2Bridge (SaveStates)

+ (BOOL)saveStateLoadedSinceBoot
{
    return s_saveStateLoadedSinceBoot;
}

+ (BOOL)isWritingMemoryCard {
    return VMManager::HasValidVM() && MemcardBusy::IsBusy();
}

+ (BOOL)hasValidSaveStateGame {
    return ARMSX2GetCurrentSaveStateIdentity(nullptr, nullptr);
}

+ (nonnull NSString *)saveStateDirectory {
    return ARMSX2NSStringFromStdString(EmuFolders::Savestates);
}

+ (nullable NSData *)saveStatePreviewPNGAtPath:(nonnull NSString *)path {
    return ARMSX2ReadSaveStatePreviewPNG(path.fileSystemRepresentation);
}

+ (nonnull NSArray<ARMSX2SaveStateSlotInfo *> *)saveStateSlots {
    std::string serial;
    u32 crc = 0;
    if (!ARMSX2GetCurrentSaveStateIdentity(&serial, &crc))
        return @[];

    NSMutableArray<ARMSX2SaveStateSlotInfo *> *slots = [NSMutableArray arrayWithCapacity:VMManager::NUM_SAVE_STATE_SLOTS + 3];
    NSFileManager *fm = [NSFileManager defaultManager];

    // -2 is the core's Auto-save file and 0 is Quick Save. Neither was ever a numbered slot on
    // iOS, so neither can hold an older manual save that an automatic write would replace.
    for (s32 slot = kOlderAutoSaveSlot; slot <= VMManager::NUM_SAVE_STATE_SLOTS; slot++) {
        if (slot == -1)
            continue;
        const std::string path = ARMSX2SaveStatePath(serial, crc, slot);
        const BOOL occupied = !path.empty() && FileSystem::FileExists(path.c_str());
        NSString *nsPath = ARMSX2NSStringFromStdString(path);

        ARMSX2SaveStateSlotInfo *info = [ARMSX2SaveStateSlotInfo new];
        info.slot = slot;
        info.occupied = occupied;
        info.filePath = nsPath;
        info.fileName = ARMSX2NSStringFromStringView(Path::GetFileName(path));

        if (occupied) {
            NSDictionary<NSFileAttributeKey, id> *attrs = [fm attributesOfItemAtPath:nsPath error:nil];
            info.modifiedDate = attrs[NSFileModificationDate];
            info.previewPNGData = ARMSX2ReadSaveStatePreviewPNG(path);
        }

        [slots addObject:info];
    }

    return slots;
}

// Manual saves, Quick Save and Auto-save all write here. Auto-save runs during play, so it skips
// any moment a state would catch half done, and zips on its own thread unless the game is closing.
static void ARMSX2WriteSaveState(s32 nativeSlot, bool automatic, bool leaving, void (^callback)(BOOL, NSString*, NSString*))
{
    std::string serial;
    u32 crc = 0;
    if (!ARMSX2GetCurrentSaveStateIdentity(&serial, &crc)) {
        NSLog(@"[ARMSX2 iOS SaveState] save rejected slot=%d validGame=0", nativeSlot);
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(NO, nil, nil); });
        return;
    }

    const std::string targetPath = VMManager::GetSaveStateFileName(serial.c_str(), crc, nativeSlot);

    dispatch_async(ARMSX2SaveStateQueue(), ^{
        bool started = false;
        bool existed = false;
        // Why an automatic save didn't run, for emulog.txt: the system log is out of a tester's reach.
        const char* skipped = "the CPU thread never ran it";
        // With zip_on_thread the core reports a failed zip later, from the zip thread.
        auto saveError = std::make_shared<std::string>();
        NSString* problem = nil;
        VMManager::WaitForSaveStateFlush();
        // The live preview runs the game on trial settings; a state saved now would keep them.
        const bool previewing = ARMSX2PerGameLivePreviewTransactions().count > 0;
        if (automatic && previewing)
            skipped = "a per-game live preview was open";
        else {
            Host::RunOnCPUThread([nativeSlot, serial, crc, automatic, leaving, &targetPath, &started, &existed, &skipped, &problem, saveError]() {
                if (!ARMSX2SaveStateIdentityMatches(serial, crc)) {
                    NSLog(@"[ARMSX2 iOS SaveState] CPU save rejected slot=%d reason=game-changed", nativeSlot);
                    skipped = "another game was running";
                    return;
                }
                existed = FileSystem::FileExists(targetPath.c_str());
                if (MemcardBusy::IsBusy()) {
                    NSLog(@"[ARMSX2 iOS SaveState] CPU save rejected slot=%d reason=memory-card-busy", nativeSlot);
                    skipped = "the game wrote to a memory card in the last few seconds";
                    problem = kMemoryCardBusy;
                    return;
                }
                if (automatic && (FileMcd_IsAutoEjecting() || (!leaving && VMManager::GetState() != VMState::Running))) {
                    skipped = "the game was paused or a memory card was ejecting";
                    return;
                }

                if (automatic) {
                    // Closing and reopening the cards, as a manual save does, stalls a running game.
                    cdvdSaveNVRAM();
                    FileMcd_Flush();
                } else if (!ARMSX2FlushNVRAMAndMemoryCards("pre-save-state")) {
                    NSLog(@"[ARMSX2 iOS SaveState] CPU save rejected slot=%d reason=pre-save-flush-failed", nativeSlot);
                    return;
                }

                // SaveState keeps the old state as .backup whatever the INI says, and posts no
                // "slot N" message: the panel and the macros show their own.
                started = true;
                VMManager::SaveState(targetPath.c_str(), automatic && !leaving, true, [saveError](const std::string& error) {
                    *saveError = error;
                });
                if (automatic)
                    Host::RemoveKeyedOSDMessage("MemcardBusy"); // The core's in-game save hint would repeat every interval.
                else if (saveError->empty())
                    ARMSX2FlushNVRAMAndMemoryCards("post-save-state");
            }, true);
        }

        VMManager::WaitForSaveStateFlush();
        const bool result = started && saveError->empty() && FileSystem::FileExists(targetPath.c_str());
        if (!saveError->empty())
            NSLog(@"[ARMSX2 iOS SaveState] save failed slot=%d error=%@", nativeSlot, ARMSX2NSStringFromStdString(*saveError));
        if (started && !result)
            problem = kNoFreeSpace;
        if (!result && existed)
            ARMSX2RestoreSaveStateBackup(targetPath);
        // Only a save over an existing state moves one to .backup; that one is what Undo brings back.
        NSString* backupToken = result && existed ? ARMSX2FileToken(targetPath + ".backup") : nil;

        NSLog(@"[ARMSX2 iOS SaveState] save finished slot=%d result=%d exists=%d",
              nativeSlot, result ? 1 : 0, FileSystem::FileExists(targetPath.c_str()) ? 1 : 0);
        if (automatic && result)
            Console.WriteLn("[SaveState] Auto-save written%s.", leaving ? " on leave" : "");
        else if (automatic)
            Console.WriteLn("[SaveState] Auto-save%s not written: %s.", leaving ? " on leave" : "",
                started ? (saveError->empty() ? "the file is missing" : saveError->c_str()) : skipped);

        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(result ? YES : NO, backupToken, problem); });
    });
}

+ (void)saveStateToSlot:(NSInteger)slot
             completion:(nullable void (^)(BOOL saved, NSString *_Nullable backupToken, NSString *_Nullable problem))completion {
    void (^callback)(BOOL, NSString*, NSString*) = [completion copy];
    if (slot < 0 || slot > VMManager::NUM_SAVE_STATE_SLOTS) {
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(NO, nil, nil); });
        return;
    }
    ARMSX2WriteSaveState(static_cast<s32>(slot), false, false, callback);
}

+ (void)logAutoSaveSkipped:(nonnull NSString *)reason {
    Console.WriteLn("[SaveState] Auto-save on leave not written: %s.", reason.UTF8String);
}

+ (void)autoSaveLeavingGame:(BOOL)leaving completion:(nullable ARMSX2SaveStateCompletion)completion {
    ARMSX2SaveStateCompletion callback = [completion copy];
    ARMSX2WriteSaveState(VMManager::SAVESTATE_SLOT_AUTOSAVE, true, leaving, ^(BOOL saved, NSString*, NSString*) {
        if (callback)
            callback(saved);
    });
}

static NSString* ARMSX2TemporaryStatePath()
{
    // No serial in the name: Clear Cache removes temporary files that carry one.
    return [NSTemporaryDirectory() stringByAppendingPathComponent:
        [NSString stringWithFormat:@"ARMSX2-undo-load-%@.p2s", [[NSUUID UUID] UUIDString]]];
}

/// CPU thread only.
static bool ARMSX2SaveTemporaryState(NSString* path)
{
    std::string failure;
    VMManager::SaveState(path.fileSystemRepresentation, false, false,
        [&failure](const std::string& error) { failure = error; });
    return failure.empty() && FileSystem::FileExists(path.fileSystemRepresentation);
}

+ (void)saveTemporaryState:(nonnull void (^)(NSString *_Nullable path))completion {
    void (^callback)(NSString*) = [completion copy];
    dispatch_async(ARMSX2SaveStateQueue(), ^{
        NSString* path = ARMSX2TemporaryStatePath();
        bool saved = false;
        VMManager::WaitForSaveStateFlush();
        Host::RunOnCPUThread([path, &saved]() {
            saved = VMManager::HasValidVM() && !MemcardBusy::IsBusy() &&
                ARMSX2FlushNVRAMAndMemoryCards("pre-temporary-state") && ARMSX2SaveTemporaryState(path);
        }, true);
        if (!saved)
            [[NSFileManager defaultManager] removeItemAtPath:path error:nil];
        dispatch_async(dispatch_get_main_queue(), ^{ callback(saved ? path : nil); });
    });
}

+ (void)loadStateFromSlot:(NSInteger)slot
         expectedModified:(nullable NSDate *)expectedModified
              keepingUndo:(BOOL)keepingUndo
               completion:(nullable void (^)(BOOL loaded, NSString *_Nullable undoPath, NSString *_Nullable problem))completion {
    const s32 nativeSlot = static_cast<s32>(slot);
    void (^callback)(BOOL, NSString*, NSString*) = [completion copy];
    std::string serial;
    u32 crc = 0;
    if (nativeSlot < kOlderAutoSaveSlot || nativeSlot == -1 ||
        nativeSlot > VMManager::NUM_SAVE_STATE_SLOTS || !ARMSX2GetCurrentSaveStateIdentity(&serial, &crc)) {
        NSLog(@"[ARMSX2 iOS SaveState] load rejected slot=%d validGame=0", nativeSlot);
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(NO, nil, nil); });
        return;
    }

    const std::string targetPath = ARMSX2SaveStatePath(serial, crc, nativeSlot);
    NSString* undoPath = keepingUndo ? ARMSX2TemporaryStatePath() : nil;

    dispatch_async(ARMSX2SaveStateQueue(), ^{
        // By value: the main-queue block below outlives this one.
        auto finish = [callback, undoPath](bool loaded, NSString* problem = nil) {
            void (^reply)(BOOL, NSString*, NSString*) = callback;
            NSString* undo = loaded ? undoPath : nil;
            if (reply)
                dispatch_async(dispatch_get_main_queue(), ^{ reply(loaded ? YES : NO, undo, problem); });
        };
        if (ARMSX2RetroAchievementsHardcoreActive()) {
            NSLog(@"[ARMSX2 iOS SaveState] load rejected slot=%d reason=hardcore-active", nativeSlot);
            finish(false);
            return;
        }

        VMManager::WaitForSaveStateFlush();
        // An automatic save queued ahead of this load may have replaced the state that was shown.
        if (expectedModified) {
            struct stat info{};
            const double modified = stat(targetPath.c_str(), &info) == 0
                ? info.st_mtimespec.tv_sec + info.st_mtimespec.tv_nsec / 1e9 : 0;
            if (std::fabs(modified - expectedModified.timeIntervalSince1970) >= 1) {
                NSLog(@"[ARMSX2 iOS SaveState] load rejected slot=%d reason=state-changed", nativeSlot);
                finish(false);
                return;
            }
        }

        if (!ARMSX2SaveStateIsIntact(targetPath)) {
            NSLog(@"[ARMSX2 iOS SaveState] load rejected slot=%d reason=damaged", nativeSlot);
            finish(false, kUnusableState);
            return;
        }

        bool flushResult = false;
        Host::RunOnCPUThread([serial, crc, &flushResult]() {
            flushResult = ARMSX2SaveStateIdentityMatches(serial, crc) &&
                ARMSX2FlushNVRAMAndMemoryCards("pre-load-state");
        }, true);
        if (flushResult)
            ARMSX2BackupAssignedMemoryCards("pre-load-state", nativeSlot, serial, crc);

        bool result = false;
        NSString* problem = nil;
        Host::RunOnCPUThread([nativeSlot, serial, crc, flushResult, undoPath, &targetPath, &result, &problem]() {
            if (!flushResult || !ARMSX2SaveStateIdentityMatches(serial, crc) || MemcardBusy::IsBusy()) {
                problem = MemcardBusy::IsBusy() ? kMemoryCardBusy : nil;
                NSLog(@"[ARMSX2 iOS SaveState] CPU load rejected slot=%d", nativeSlot);
                return;
            }
            if (undoPath && !ARMSX2SaveTemporaryState(undoPath)) {
                [[NSFileManager defaultManager] removeItemAtPath:undoPath error:nil];
                NSLog(@"[ARMSX2 iOS SaveState] CPU load cancelled slot=%d reason=undo-state-failed", nativeSlot);
                problem = kNoFreeSpace;
                return;
            }
            Error error;
            result = nativeSlot == kOlderAutoSaveSlot ? VMManager::LoadState(targetPath.c_str(), &error) :
                                                        VMManager::LoadStateFromSlot(nativeSlot, false, &error);
            if (result) {
                s_saveStateLoadedSinceBoot = true;
            } else {
                problem = kUnusableState;
                // An intact state the core refuses halfway resets the game, a running one only when it leaves
                // Execute(). This comes after that, and loads the moment before the attempt.
                if (undoPath) {
                    VMManager::RunAtExecutionBoundary([undoPath] {
                        if (VMManager::HasValidVM())
                            VMManager::LoadState(undoPath.fileSystemRepresentation);
                        [[NSFileManager defaultManager] removeItemAtPath:undoPath error:nil];
                    });
                }
            }
            // Its message names slot -2 or 0; the app says what was loaded.
            Host::RemoveKeyedOSDMessage("LoadStateFromSlot");
            NSLog(@"[ARMSX2 iOS SaveState] CPU load finished slot=%d result=%d error=%@", nativeSlot, result ? 1 : 0,
                  ARMSX2NSStringFromStdString(error.GetDescription()));
        }, true);
        finish(result, problem);
    });
}

+ (void)stepFrames {
    Host::RunOnCPUThread([]() {
        if (VMManager::GetState() == VMState::Paused)
            VMManager::FrameAdvance(3);
    });
}
+ (void)undoLoadStateFromPath:(nonnull NSString *)path completion:(nullable void (^)(BOOL loaded, NSString *_Nullable problem))completion {
    void (^callback)(BOOL, NSString*) = [completion copy];
    // Not the save state identity: a disc without a checksum has none, and Macro Studio goes back in it too.
    const std::string serial = VMManager::GetDiscSerial();
    const u32 crc = VMManager::GetDiscCRC();
    dispatch_async(ARMSX2SaveStateQueue(), ^{
        bool result = false;
        NSString* problem = nil;
        VMManager::WaitForSaveStateFlush();
        if (ARMSX2SaveStateIsIntact(path.fileSystemRepresentation)) {
            // No memory card backup here: undoing a load doubled them and pruned older ones away.
            Host::RunOnCPUThread([serial, crc, path, &result, &problem]() {
                if (!VMManager::HasValidVM() || VMManager::GetDiscSerial() != serial || VMManager::GetDiscCRC() != crc || MemcardBusy::IsBusy() ||
                    !FileSystem::FileExists(path.fileSystemRepresentation)) {
                    problem = MemcardBusy::IsBusy() ? kMemoryCardBusy : nil;
                    return;
                }
                Error error;
                result = VMManager::LoadState(path.fileSystemRepresentation, &error);
                if (result)
                    s_saveStateLoadedSinceBoot = true;
            }, true);
        }
        if (result)
            [[NSFileManager defaultManager] removeItemAtPath:path error:nil];
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(result ? YES : NO, problem); });
    });
}

+ (void)discardUndoLoadStateAtPath:(nonnull NSString *)path {
    dispatch_async(ARMSX2SaveStateQueue(), ^{
        [[NSFileManager defaultManager] removeItemAtPath:path error:nil];
    });
}

static void ARMSX2WithSaveStateSlotPath(NSInteger slot, ARMSX2SaveStateCompletion completion,
    bool (^body)(const std::string& path))
{
    ARMSX2SaveStateCompletion callback = [completion copy];
    std::string serial;
    u32 crc = 0;
    const s32 nativeSlot = static_cast<s32>(slot);
    if (nativeSlot < VMManager::SAVESTATE_SLOT_AUTOSAVE || nativeSlot == -1 ||
        nativeSlot > VMManager::NUM_SAVE_STATE_SLOTS || !ARMSX2GetCurrentSaveStateIdentity(&serial, &crc)) {
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(NO); });
        return;
    }
    const std::string path = VMManager::GetSaveStateFileName(serial.c_str(), crc, nativeSlot);
    dispatch_async(ARMSX2SaveStateQueue(), ^{
        VMManager::WaitForSaveStateFlush();
        const bool result = body(path);
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(result ? YES : NO); });
    });
}

+ (void)deleteSaveStateInSlot:(NSInteger)slot completion:(nullable ARMSX2SaveStateCompletion)completion {
    ARMSX2WithSaveStateSlotPath(slot, completion, ^bool(const std::string& path) {
        const std::string held = ARMSX2HeldPath(path);
        if (renamex_np(path.c_str(), held.c_str(), RENAME_EXCL) != 0)
            return false;
        const std::string backup = path + ".backup";
        if (FileSystem::FileExists(backup.c_str()))
            renamex_np(backup.c_str(), ARMSX2HeldPath(backup).c_str(), RENAME_EXCL);
        NSLog(@"[ARMSX2 iOS SaveState] delete held path=%@", ARMSX2NSStringFromStdString(path));
        return true;
    });
}

+ (void)restoreDeletedSaveStateInSlot:(NSInteger)slot completion:(nullable ARMSX2SaveStateCompletion)completion {
    ARMSX2WithSaveStateSlotPath(slot, completion, ^bool(const std::string& path) {
        return !FileSystem::FileExists(path.c_str()) && ARMSX2RestoreHeldSaveState(path);
    });
}

+ (void)finishDeletingSaveStateInSlot:(NSInteger)slot {
    ARMSX2WithSaveStateSlotPath(slot, nil, ^bool(const std::string& path) {
        FileSystem::DeleteFilePath(ARMSX2HeldPath(path).c_str());
        FileSystem::DeleteFilePath(ARMSX2HeldPath(path + ".backup").c_str());
        return true;
    });
}

+ (void)undoSaveOverInSlot:(NSInteger)slot backupToken:(nonnull NSString *)backupToken
                completion:(nullable ARMSX2SaveStateCompletion)completion {
    ARMSX2WithSaveStateSlotPath(slot, completion, ^bool(const std::string& path) {
        const std::string backup = path + ".backup";
        const std::string held = ARMSX2HeldPath(path);
        // Another save since then replaced the backup; putting it back would lose that save.
        if (![ARMSX2FileToken(backup) isEqualToString:backupToken] ||
            renamex_np(path.c_str(), held.c_str(), RENAME_EXCL) != 0)
            return false;
        if (renamex_np(backup.c_str(), path.c_str(), RENAME_EXCL) != 0) {
            renamex_np(held.c_str(), path.c_str(), RENAME_EXCL);
            return false;
        }
        FileSystem::DeleteFilePath(held.c_str());
        return true;
    });
}

+ (double)currentGamePlayedSeconds {
    std::string serial;
    if (!ARMSX2GetCurrentSaveStateIdentity(&serial, nullptr))
        return 0;
    return static_cast<double>(GameList::GetPlayedTimeForSerial(serial)) +
        static_cast<double>(VMManager::GetSessionPlayedTime());
}

@end
