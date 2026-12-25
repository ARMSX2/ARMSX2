// ARMSX2Bridge+MemoryCards.mm — memory cards and ZIP import
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2BridgeInternal.h"

#include "Config.h"
#include "SIO/Memcard/MemcardBackup.h"
#include "SIO/Memcard/MemoryCardFile.h"
#include "SIO/Memcard/MemoryCardFolder.h"
#include "VMManager.h"
#include "pcsx2/INISettingsInterface.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/ZipHelpers.h"

#include "IOSRuntime.h"
#include "SavesArchive.h"

#include <memory>

static NSString* ARMSX2SanitizedMemoryCardName(NSString* name)
{
    NSString* trimmed = [name stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if (trimmed.length == 0)
        return @"";

    NSMutableString* sanitized = [NSMutableString stringWithCapacity:trimmed.length];
    NSCharacterSet* invalid = [NSCharacterSet characterSetWithCharactersInString:@"/\\:?%*|\"<>"];
    for (NSUInteger i = 0; i < trimmed.length; i++) {
        unichar ch = [trimmed characterAtIndex:i];
        [sanitized appendString:[invalid characterIsMember:ch] ? @"_" : [NSString stringWithCharacters:&ch length:1]];
    }

    while ([sanitized containsString:@".."])
        [sanitized replaceOccurrencesOfString:@".." withString:@"_" options:0 range:NSMakeRange(0, sanitized.length)];

    if (sanitized.pathExtension.length == 0)
        [sanitized appendString:@".ps2"];

    return sanitized;
}

static MemoryCardFileType ARMSX2MemoryCardFileTypeForSizeMB(NSInteger sizeMB)
{
    switch (sizeMB) {
    case 8:
        return MemoryCardFileType::PS2_8MB;
    case 16:
        return MemoryCardFileType::PS2_16MB;
    case 32:
        return MemoryCardFileType::PS2_32MB;
    case 64:
        return MemoryCardFileType::PS2_64MB;
    default:
        return MemoryCardFileType::Unknown;
    }
}

// Where the superblock of a folder card is: "" at the top of the archive, or "NAME/" in its one folder with one.
static std::optional<std::string> ARMSX2FolderCardRoot(zip_t* archive, zip_int64_t count)
{
    static constexpr std::string_view superblock = "_pcsx2_superblock";
    std::optional<std::string> root;
    for (zip_int64_t i = 0; i < count; i++) {
        const char* const raw = zip_get_name(archive, static_cast<zip_uint64_t>(i), ZIP_FL_ENC_GUESS);
        const std::string_view name = raw ? raw : "";
        if (!name.ends_with(superblock) || name.starts_with("__MACOSX/"))
            continue;
        const std::string_view folder = name.substr(0, name.size() - superblock.size());
        if (folder.empty())
            return std::string();
        if (folder.find('/') != folder.size() - 1)
            continue;
        if (root.has_value())
            return std::nullopt;
        root = folder;
    }
    return root;
}

static NSString* ARMSX2ExtractFolderCard(zip_t* archive, zip_int64_t count, const std::string& root, NSURL* archiveURL, NSString* directory)
{
    // More than a full 8 MB card can hold, in files and in bytes.
    static constexpr zip_int64_t kMaxEntries = 20000;
    static const zip_uint64_t kMaxFolderCardBytes = 128 * 1024 * 1024;

    NSString* name = root.empty() ? archiveURL.lastPathComponent.stringByDeletingPathExtension :
                                    ARMSX2NSStringFromStdString(root.substr(0, root.size() - 1));
    // The core only lists cards by their file type.
    if (![name.pathExtension.lowercaseString isEqualToString:@"ps2"])
        name = [name stringByAppendingPathExtension:@"ps2"];
    NSFileManager* files = NSFileManager.defaultManager;
    NSString* destination = [directory stringByAppendingPathComponent:name];
    if (count > kMaxEntries || name.length == 0 || [name hasPrefix:@"."] || [files fileExistsAtPath:destination])
        return nil;

    zip_uint64_t bytes = 0;
    bool ok = [files createDirectoryAtPath:destination withIntermediateDirectories:YES attributes:nil error:nil];
    for (zip_int64_t i = 0; ok && i < count; i++) {
        zip_stat_t stat = {};
        if (zip_stat_index(archive, static_cast<zip_uint64_t>(i), ZIP_FL_ENC_GUESS, &stat) != 0 || !stat.name) {
            ok = false;
            break;
        }
        const std::string_view entry = stat.name;
        if (!entry.starts_with(root) || entry.ends_with('/') || entry.starts_with("__MACOSX/"))
            continue;
        const std::string relative(entry.substr(root.size()));
        if (relative.starts_with('/') || relative.find("..") != std::string::npos || relative.find('\\') != std::string::npos)
            continue;
        auto file = zip_fopen_index_managed(archive, static_cast<zip_uint64_t>(i), ZIP_FL_ENC_GUESS);
        const std::optional<std::vector<u8>> data =
            file && (stat.valid & ZIP_STAT_SIZE) && stat.size <= kMaxFolderCardBytes ? ReadBinaryFileInZip(file.get()) : std::nullopt;
        if (!data.has_value() || data->size() > kMaxFolderCardBytes - bytes) {
            ok = false;
            break;
        }
        bytes += data->size();
        NSString* path = [destination stringByAppendingPathComponent:ARMSX2NSStringFromStdString(relative)];
        ok = [files createDirectoryAtPath:path.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil] &&
             [[NSData dataWithBytes:data->data() length:data->size()] writeToFile:path atomically:NO];
    }
    if (!ok) {
        [files removeItemAtPath:destination error:nil];
        return nil;
    }
    NSLog(@"[ARMSX2 iOS Memcards] Extracted folder card %@ from %@", name, archiveURL.lastPathComponent);
    return name;
}

@implementation ARMSX2MemoryCardBackup
@end

@implementation ARMSX2Bridge (MemoryCards)

+ (nullable NSData *)saveFileInArchive:(nonnull NSURL *)archiveURL {
    auto zip = zip_open_managed(archiveURL.fileSystemRepresentation, ZIP_RDONLY, nullptr);
    if (!zip)
        return nil;

    NSSet *types = [NSSet setWithObjects:@"psv", @"psu", @"ps2", @"mc2", nil];
    for (zip_int64_t i = 0; i < zip_get_num_entries(zip.get(), 0); i++) {
        zip_stat_t stat = {};
        if (zip_stat_index(zip.get(), i, 0, &stat) != 0 || !stat.name || stat.size > 80 * 1024 * 1024)
            continue;
        NSString *name = [NSString stringWithUTF8String:stat.name];
        if ([name.lastPathComponent hasPrefix:@"."] || ![types containsObject:name.pathExtension.lowercaseString ?: @""])
            continue;
        NSMutableData *data = [NSMutableData dataWithLength:stat.size];
        auto file = zip_fopen_index_managed(zip.get(), i, 0);
        if (file && zip_fread(file.get(), data.mutableBytes, stat.size) == static_cast<zip_int64_t>(stat.size))
            return data;
    }
    return nil;
}

+ (nullable NSString *)extractMemoryCardArchiveAtURL:(nonnull NSURL *)archiveURL {
    return [self extractMemoryCardArchiveAtURL:archiveURL toDirectory:[self memoryCardDirectory]];
}

+ (nullable NSString *)extractMemoryCardArchiveAtURL:(nonnull NSURL *)archiveURL
                                         toDirectory:(nonnull NSString *)memcardDir {
    static const zip_uint64_t kMaxMemcardEntryBytes = 128 * 1024 * 1024;
    static const zip_int64_t kMaxMemcardTotalEntries = 64;

    if (!archiveURL.isFileURL) {
        return nil;
    }

    zip_error_t ze = {};
    auto zf = zip_open_managed(archiveURL.path.UTF8String, ZIP_RDONLY, &ze);
    if (!zf) {
        NSLog(@"[ARMSX2 iOS Memcards] Could not open archive %@: %s",
              archiveURL.lastPathComponent, zip_error_strerror(&ze));
        return nil;
    }

    const zip_int64_t count = zip_get_num_entries(zf.get(), 0);
    if (const std::optional<std::string> root = ARMSX2FolderCardRoot(zf.get(), count))
        return ARMSX2ExtractFolderCard(zf.get(), count, *root, archiveURL, memcardDir);
    if (count > kMaxMemcardTotalEntries) {
        NSLog(@"[ARMSX2 iOS Memcards] Archive has too many entries (%lld); skipping %@.",
              static_cast<long long>(count), archiveURL.lastPathComponent);
        return nil;
    }

    for (zip_uint64_t i = 0; i < static_cast<zip_uint64_t>(std::max<zip_int64_t>(count, 0)); i++) {
        zip_stat_t stat = {};
        if (zip_stat_index(zf.get(), i, ZIP_FL_ENC_GUESS, &stat) != 0 || !stat.name)
            continue;
        if ((stat.valid & ZIP_STAT_SIZE) && stat.size > kMaxMemcardEntryBytes)
            continue;

        NSString *entryName = [NSString stringWithUTF8String:stat.name];
        if (entryName.length == 0 || [entryName hasSuffix:@"/"])
            continue;
        if ([entryName containsString:@"__MACOSX"] || [entryName containsString:@".."])
            continue;
        if (![entryName.pathExtension.lowercaseString isEqualToString:@"ps2"])
            continue;

        NSString *safeName = entryName.lastPathComponent;
        if ([safeName hasPrefix:@"."])
            continue;
        NSString *base = safeName.stringByDeletingPathExtension;
        for (int number = 2; [NSFileManager.defaultManager fileExistsAtPath:[memcardDir stringByAppendingPathComponent:safeName]]; number++)
            safeName = [NSString stringWithFormat:@"%@ %d.ps2", base, number];

        auto file = zip_fopen_index_managed(zf.get(), i, ZIP_FL_ENC_GUESS);
        if (!file)
            continue;
        std::optional<std::vector<u8>> data = ReadBinaryFileInZip(file.get());
        if (!data.has_value() || data->empty() || data->size() > kMaxMemcardEntryBytes)
            continue;

        NSString *destinationPath = [memcardDir stringByAppendingPathComponent:safeName];
        if (![destinationPath hasPrefix:[memcardDir stringByAppendingString:@"/"]])
            continue;

        NSData *nsdata = [NSData dataWithBytes:data->data() length:data->size()];
        if ([nsdata writeToFile:destinationPath atomically:YES]) {
            NSLog(@"[ARMSX2 iOS Memcards] Extracted %@ from %@", safeName, archiveURL.lastPathComponent);
            return safeName;
        }
    }

    NSLog(@"[ARMSX2 iOS Memcards] No .ps2 memory card found in %@",
          archiveURL.lastPathComponent);
    return nil;
}

#pragma mark - Memory cards

+ (nonnull NSString *)memoryCardDirectory {
    FileSystem::CreateDirectoryPath(EmuFolders::MemoryCards.c_str(), false);
    return ARMSX2NSStringFromStdString(EmuFolders::MemoryCards);
}

+ (nonnull NSArray<NSString *> *)availableMemoryCards {
    [self memoryCardDirectory];

    std::vector<AvailableMcdInfo> cards = FileMcd_GetAvailableCards(true);
    NSMutableArray<NSString *> *names = [NSMutableArray arrayWithCapacity:cards.size()];
    for (const AvailableMcdInfo& card : cards) {
        NSString* name = ARMSX2NSStringFromStdString(card.name);
        if (name.length > 0)
            [names addObject:name];
    }

    return names;
}

+ (nullable NSString *)memoryCardNameForSlot:(NSInteger)slot {
    if (slot < 1 || slot > 8)
        return nil;

    const uint nativeSlot = static_cast<uint>(slot - 1);
    char key[32];
    std::snprintf(key, sizeof(key), "Slot%u_Filename", nativeSlot + 1);

    std::string value = EmuConfig.Mcd[nativeSlot].Filename;
    if (ARMSX2HasBaseSettings())
        value = Host::GetBaseStringSettingValue("MemoryCards", key, value.c_str());

    return ARMSX2NSStringFromStdString(value);
}

+ (void)setMemoryCardName:(nonnull NSString *)name forSlot:(NSInteger)slot enabled:(BOOL)enabled {
    if (slot < 1 || slot > 8)
        return;

    const uint nativeSlot = static_cast<uint>(slot - 1);
    const std::string nativeName(name.UTF8String ?: "");
    char enableKey[32];
    char fileKey[32];
    std::snprintf(enableKey, sizeof(enableKey), "Slot%u_Enable", nativeSlot + 1);
    std::snprintf(fileKey, sizeof(fileKey), "Slot%u_Filename", nativeSlot + 1);

    if (ARMSX2HasBaseSettings()) {
        ARMSX2EditBaseSettings([&](SettingsInterface& si) {
            si.SetBoolValue("MemoryCards", enableKey, enabled);
            si.SetStringValue("MemoryCards", fileKey, nativeName.c_str());
        });
        Host::CommitBaseSettingChanges();
    }

    // EmuConfig holds the cards of the running game and reads these settings at the next start.
    NSLog(@"[ARMSX2Bridge] MemoryCard slot=%ld enabled=%d name=%@", static_cast<long>(slot), enabled ? 1 : 0, name);
}

+ (BOOL)createMemoryCardNamed:(nonnull NSString *)name sizeMB:(NSInteger)sizeMB folder:(BOOL)folder {
    [self memoryCardDirectory];

    NSString* sanitized = ARMSX2SanitizedMemoryCardName(name);
    if (sanitized.length == 0)
        return NO;

    const std::string nativeName(sanitized.UTF8String ?: "");
    const std::string fullPath(Path::Combine(EmuFolders::MemoryCards, nativeName));
    if (FileSystem::FileExists(fullPath.c_str()) || FileSystem::DirectoryExists(fullPath.c_str())) {
        NSLog(@"[ARMSX2Bridge] MemoryCard create refused, already exists: %@", sanitized);
        return NO;
    }

    const MemoryCardType cardType = folder ? MemoryCardType::Folder : MemoryCardType::File;
    const MemoryCardFileType fileType = folder ? MemoryCardFileType::Unknown : ARMSX2MemoryCardFileTypeForSizeMB(sizeMB);
    if (!folder && fileType == MemoryCardFileType::Unknown)
        return NO;

    const bool result = FileMcd_CreateNewCard(nativeName, cardType, fileType);
    NSLog(@"[ARMSX2Bridge] MemoryCard create name=%@ folder=%d size=%ld result=%d",
          sanitized, folder ? 1 : 0, static_cast<long>(sizeMB), result ? 1 : 0);
    return result ? YES : NO;
}

+ (BOOL)deleteMemoryCardNamed:(nonnull NSString *)name {
    [self memoryCardDirectory];

    const std::string nativeName(name.UTF8String ?: "");
    // Reject anything that looks like a path; names are single on-disk entries in the cards dir.
    if (nativeName.empty() ||
        nativeName.find('/') != std::string::npos ||
        nativeName.find('\\') != std::string::npos ||
        nativeName.find("..") != std::string::npos) {
        return NO;
    }

    if (VMManager::GetState() != VMState::Shutdown) {
        for (const auto& card : EmuConfig.Mcd) {
            if (card.Enabled && card.Filename == nativeName)
                return NO;
        }
    }

    const std::string fullPath(Path::Combine(EmuFolders::MemoryCards, nativeName));

    bool ok = false;
    if (FileSystem::FileExists(fullPath.c_str()))
        ok = FileSystem::DeleteFilePath(fullPath.c_str());
    else if (FileSystem::DirectoryExists(fullPath.c_str()))
        ok = FileSystem::RecursiveDeleteDirectory(fullPath.c_str());
    else
        return YES; // already gone — treat as success

    // Self-heal: clear any slot still pointing at the deleted card so it does not
    // reference a stale filename at the next VM boot.
    if (ok) {
        for (NSInteger slot = 1; slot <= 2; slot++) {
            if ([[self memoryCardNameForSlot:slot] isEqualToString:name])
                [self setMemoryCardName:@"" forSlot:slot enabled:NO];
        }
    }

    NSLog(@"[ARMSX2Bridge] MemoryCard delete name=%@ result=%d", name, ok ? 1 : 0);
    return ok ? YES : NO;
}

#pragma mark - Changing a card's saves

+ (BOOL)areMemoryCardsClosed {
    return VMManager::GetState() == VMState::Shutdown;
}

+ (BOOL)convertMemoryCardAtPath:(nonnull NSString *)source toPath:(nonnull NSString *)destination {
    const std::string from(source.UTF8String ?: ""), to(destination.UTF8String ?: "");
    if (from.empty() || to.empty() || FileSystem::FileExists(to.c_str()) || FileSystem::DirectoryExists(to.c_str()))
        return NO;

    Pcsx2Config::McdOptions config;
    config.Enabled = true;
    config.Type = MemoryCardType::Folder;
    // On the heap: it holds the card's whole FAT, half of what a worker thread's stack has.
    const auto card = std::make_unique<FolderMemoryCard>();

    if (FileSystem::DirectoryExists(from.c_str())) {
        card->Open(from, config, (8 * 1024 * 1024) / FolderMemoryCard::ClusterSize, false, "");
        if (!card->IsFormatted() || card->GetSizeInClusters() * FolderMemoryCard::ClusterSizeRaw != FolderMemoryCard::TotalSizeRaw) {
            card->Close(false);
            return NO;
        }
        std::vector<u8> data(FolderMemoryCard::TotalSizeRaw);
        for (u32 address = 0; address < data.size(); address += FolderMemoryCard::PageSizeRaw)
            card->Read(data.data() + address, address, FolderMemoryCard::PageSizeRaw);
        card->Close(false);
        // Saves can lie elsewhere now. A new mark in the place of FileMemoryCard's own has the game read the card again after a state loads.
        const u64 mark = static_cast<u64>(NSDate.date.timeIntervalSince1970 * 1e6);
        std::memcpy(data.data() + 0x210, &mark, sizeof(mark));
        return FileSystem::WriteBinaryFile(to.c_str(), data.data(), data.size()) ? YES : NO;
    }

    std::optional<std::vector<u8>> data = FileSystem::ReadBinaryFile(from.c_str());
    if (!data.has_value() || data->size() != static_cast<size_t>(FolderMemoryCard::TotalSizeRaw))
        return NO;
    // Played through once with nothing written, so a damaged card fails before it leaves files behind.
    for (const bool simulated : {true, false}) {
        card->Open(to, config, 0, false, "", simulated);
        for (u32 address = 0; address < data->size(); address += FolderMemoryCard::PageSizeRaw)
            card->Save(data->data() + address, address, FolderMemoryCard::PageSizeRaw);
        card->Close();
    }
    return YES;
}

+ (BOOL)backUpMemoryCardAtPath:(nonnull NSString *)path {
    if (![self areMemoryCardsClosed])
        return NO;
    MemcardBackup::Store store(path.stringByDeletingLastPathComponent.UTF8String ?: "",
                               MemcardBackup::Store::ForDataRoot().BackupsDir());
    std::string error;
    const std::optional<MemcardBackup::Snapshot> kept =
        store.BackUpNow(path.lastPathComponent.UTF8String ?: "", std::string(), &error);
    if (kept.has_value() && kept->healthy && !kept->hash.empty())
        return YES;
    NSLog(@"[ARMSX2Bridge] MemoryCard backup failed name=%@: %s", path.lastPathComponent, error.c_str());
    return NO;
}

+ (nonnull NSArray<ARMSX2MemoryCardBackup *> *)memoryCardBackupsForCardNamed:(nonnull NSString *)name {
    NSMutableArray<ARMSX2MemoryCardBackup *>* found = [NSMutableArray array];
    for (const MemcardBackup::Snapshot& snapshot : MemcardBackup::Store::ForDataRoot().List(name.UTF8String ?: "")) {
        ARMSX2MemoryCardBackup* backup = [ARMSX2MemoryCardBackup new];
        backup.path = ARMSX2NSStringFromStdString(snapshot.path);
        backup.takenAt = [NSDate dateWithTimeIntervalSince1970:static_cast<double>(snapshot.taken_at_ms) / 1000.0];
        backup.sizeBytes = snapshot.size_bytes;
        backup.byteCount = FileSystem::GetPathFileSize(snapshot.path.c_str());
        backup.healthy = snapshot.healthy;
        backup.beforeRestore = snapshot.reason == MemcardBackup::Reason::PreRestore;
        backup.game = ARMSX2NSStringFromStdString(snapshot.game);
        [found addObject:backup];
    }
    return found;
}

#pragma mark - Memory card backups

/// The likely refusals of the core in words that are translated.
static NSString *ARMSX2MemoryCardBackupProblem(const MemcardBackup::Outcome& outcome)
{
    if (outcome.ok)
        return nil;
    if (VMManager::GetState() != VMState::Shutdown)
        return @"Close the game first, then try again.";
    for (const char* full : {"could not be backed up first", "disk full", "Writing the backup failed"}) {
        if (outcome.detail.find(full) != std::string::npos)
            return @"Check that the device has free space, then try again.";
    }
    return ARMSX2NSStringFromStdString(outcome.detail);
}

+ (nonnull NSArray<NSString *> *)memoryCardsWithBackups {
    NSMutableArray<NSString *> *names = [NSMutableArray array];
    for (const std::string& name : MemcardBackup::Store::ForDataRoot().CardsWithBackups())
        [names addObject:ARMSX2NSStringFromStdString(name)];
    return names;
}

+ (nullable NSString *)backUpMemoryCard:(nonnull NSString *)name {
    const MemcardBackup::Store store = MemcardBackup::Store::ForDataRoot();
    const std::vector<MemcardBackup::Snapshot> backups = store.List(name.UTF8String);
    std::string hash;
    if (!backups.empty() && backups.front().healthy &&
        MemcardBackup::HashCard(store.CardPath(name.UTF8String), &hash) && hash == backups.front().hash)
        return nil;
    return ARMSX2MemoryCardBackupProblem(MemcardBackup::BackUpCardNow(name.UTF8String));
}

+ (nullable NSString *)restoreMemoryCardBackup:(nonnull NSString *)path ofCard:(nonnull NSString *)name {
    // A backup that is gone keeps only its path, and the core reports that.
    MemcardBackup::Snapshot chosen{.path = path.UTF8String, .card = name.UTF8String};
    for (const MemcardBackup::Snapshot& snapshot : MemcardBackup::Store::ForDataRoot().List(chosen.card)) {
        if (snapshot.path == chosen.path)
            chosen = snapshot;
    }
    return ARMSX2MemoryCardBackupProblem(MemcardBackup::RestoreSnapshot(chosen));
}

#pragma mark - All saves in one file

static SavesArchive::Watcher ARMSX2WatchSaves(NSProgress *progress)
{
    progress.kind = NSProgressKindFile;
    return {[progress](u64 done, u64 total) {
                progress.totalUnitCount = total;
                progress.completedUnitCount = done;
            },
        [progress] { return progress.cancelled || VMManager::GetState() != VMState::Shutdown; }};
}

static NSString *ARMSX2SavesProblem(SavesArchive::Status status)
{
    switch (status) {
        case SavesArchive::Status::Stopped:
            return VMManager::GetState() != VMState::Shutdown ? @"Close the game first, then try again." : nil;
        case SavesArchive::Status::Empty:
            return @"There are no saves to back up yet.";
        case SavesArchive::Status::NotABackup:
            return @"This is not an ARMSX2 backup, or the file is damaged.";
        case SavesArchive::Status::NoSpace:
            return @"Check that the device has free space, then try again.";
        case SavesArchive::Status::WriteFailed:
            return @"The backup could not be made. Try again.";
        default:
            return nil;
    }
}

static ARMSX2SavesResult *ARMSX2MakeSavesResult(const SavesArchive::Result& result)
{
    NSLog(@"[ARMSX2Bridge] saves status=%d cards=%d states=%d damaged=%d failed=%d withoutSlot=%d", static_cast<int>(result.status),
          result.cards, result.states, result.damaged, result.failed, result.no_slot);

    ARMSX2SavesResult *made = [[ARMSX2SavesResult alloc] init];
    made.problem = ARMSX2SavesProblem(result.status);
    made.cards = result.cards;
    made.states = result.states;
    made.damaged = result.damaged;
    made.failed = result.failed;
    made.withoutSlot = result.no_slot;
    return made;
}

+ (nonnull ARMSX2SavesResult *)writeSavesToPath:(nonnull NSString *)path card:(nullable NSString *)card freeBytes:(int64_t)freeBytes progress:(nonnull NSProgress *)progress {
    VMManager::WaitForSaveStateFlush();
    std::vector<std::string> cards;
    for (NSString *name in card ? @[card] : [self availableMemoryCards])
        cards.push_back(name.UTF8String);
    return ARMSX2MakeSavesResult(SavesArchive::Write(path.fileSystemRepresentation, MemcardBackup::Store::ForDataRoot(), cards,
        card ? std::string() : EmuFolders::Savestates, freeBytes, ARMSX2WatchSaves(progress)));
}

+ (nonnull ARMSX2SavesResult *)restoreSavesFromPath:(nonnull NSString *)path staging:(nonnull NSString *)staging freeBytes:(int64_t)freeBytes progress:(nonnull NSProgress *)progress {
    VMManager::WaitForSaveStateFlush();
    [self memoryCardDirectory];
    FileSystem::CreateDirectoryPath(EmuFolders::Savestates.c_str(), false);
    MemcardBackup::Store store = MemcardBackup::Store::ForDataRoot();
    return ARMSX2MakeSavesResult(SavesArchive::Restore(path.fileSystemRepresentation, store, EmuFolders::Savestates,
        staging.fileSystemRepresentation, freeBytes, ARMSX2WatchSaves(progress)));
}

@end
