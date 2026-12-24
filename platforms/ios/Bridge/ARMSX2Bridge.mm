// ARMSX2Bridge.mm — ObjC bridge implementation
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2BridgeInternal.h"

#include "Config.h"
#include "CDVD/CDVDcommon.h"
#include "VMManager.h"
#include "Patch.h"
#include "GameList.h"
#include "GameDatabase.h"
#include "Elfheader.h"
#include "pcsx2/Host.h"
#include "pcsx2/INISettingsInterface.h"
#include "common/FileSystem.h"

#include "IOSRuntime.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string_view>

@implementation ARMSX2SaveStateSlotInfo
@end

@implementation ARMSX2BIOSInfo
@end

@implementation ARMSX2RetroAchievementsToastInfo
@end

@implementation ARMSX2SavesResult
@end

static NSString* ARMSX2RegionFallbackForSerial(const std::string& serial)
{
    std::string normalized;
    normalized.reserve(serial.size());
    for (const char ch : serial)
    {
        if (ch != '-' && ch != '_' && ch != ' ')
            normalized.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    }

    auto startsWith = [&normalized](const char* prefix) {
        return normalized.rfind(prefix, 0) == 0;
    };

    if (startsWith("SLUS") || startsWith("SCUS") || startsWith("PBPX"))
        return @"NTSC-U";
    if (startsWith("SLES") || startsWith("SCES") || startsWith("SLED") || startsWith("SCED"))
        return @"PAL";
    if (startsWith("SLPS") || startsWith("SLPM") || startsWith("SCPS") || startsWith("PCPX") || startsWith("SCAJ"))
        return @"NTSC-J";
    if (startsWith("SLKA") || startsWith("SCKA"))
        return @"NTSC-K";
    if (startsWith("SCCS"))
        return @"NTSC-C";
    if (startsWith("SLAJ"))
        return @"NTSC-HK";

    return nil;
}

static BOOL ARMSX2ExternalGameRecordScanDisabled(NSDictionary* record, NSURL* url)
{
    if (ARMSX2ExternalGameRecordIsCloudProvider(record, url))
        return YES;

    return NO;
}

// relativeName keeps the folder, as in "God of War/disc.iso". depth is how many folders down it looks.
static void ARMSX2EnumerateGameImages(NSString* root, NSUInteger depth, void (^block)(NSString* absolutePath, NSString* relativeName))
{
    NSFileManager* fm = [NSFileManager defaultManager];
    BOOL isDir = NO;
    if (root.length == 0 || block == nil || ![fm fileExistsAtPath:root isDirectory:&isDir] || !isDir)
        return;

    NSString* prefix = [root.stringByStandardizingPath stringByAppendingString:@"/"];
    NSString* extractedDisc = [fm fileExistsAtPath:[prefix stringByAppendingString:@"SYSTEM.CNF"]] ? prefix : nil;
    NSDirectoryEnumerator<NSURL*>* enumerator =
        [fm enumeratorAtURL:[NSURL fileURLWithPath:root isDirectory:YES]
 includingPropertiesForKeys:@[NSURLIsDirectoryKey]
                    options:NSDirectoryEnumerationSkipsHiddenFiles
               errorHandler:^BOOL(NSURL* url, NSError* error) {
                   NSLog(@"[ARMSX2Bridge] Game scan skipped %@ error=%@", url.path, error.localizedDescription);
                   return YES;
               }];
    for (NSURL* url in enumerator) {
        NSString* path = url.path;
        NSString* full = path.stringByStandardizingPath;
        const BOOL inExtractedDisc = extractedDisc && [full hasPrefix:extractedDisc];
        NSNumber* isDirectory = nil;
        if ([url getResourceValue:&isDirectory forKey:NSURLIsDirectoryKey error:nil] && isDirectory.boolValue) {
            if (enumerator.level > depth)
                [enumerator skipDescendants];
            else if (!inExtractedDisc && [fm fileExistsAtPath:[full stringByAppendingPathComponent:@"SYSTEM.CNF"]])
                extractedDisc = [full stringByAppendingString:@"/"];
            continue;
        }

        NSString* rel = [full hasPrefix:prefix] ? [full substringFromIndex:prefix.length] : full.lastPathComponent;
        NSString* ext = rel.pathExtension.lowercaseString;
        const BOOL isBin = [ext isEqualToString:@"bin"];
        // An extracted disc has IMG and BIN files of its own.
        if (inExtractedDisc && (isBin || [ext isEqualToString:@"img"]))
            continue;
        // The audio tracks of a CD that was split into BIN files.
        if (isBin && [rel rangeOfString:@"\\(track 0*([2-9]|[1-9]\\d)\\)" options:NSRegularExpressionSearch | NSCaseInsensitiveSearch].location != NSNotFound)
            continue;
        // Reading a GZ unpacks all of it, so in a folder only one that is named as a disc counts.
        if (enumerator.level > 1 && [ext isEqualToString:@"gz"] &&
            ![@[@"iso", @"bin", @"img"] containsObject:rel.stringByDeletingPathExtension.pathExtension.lowercaseString])
            continue;
        if (!ARMSX2IsSupportedGameImageAtPath(path))
            continue;

        block(path, rel);
    }
}

// Documents/hostfs is Android's hostfs folder: an extracted disc for host: with its ELF somewhere inside.
// Only the ELFs are games; the disc's own files are data. Names go through Documents, which
// ARMSX2ResolveISOPath already searches.
static void ARMSX2EnumerateHostfsELFs(NSString* documents, void (^block)(NSString* absolutePath, NSString* relativeName))
{
    ARMSX2EnumerateGameImages([documents stringByAppendingPathComponent:@"hostfs"], NSUIntegerMax, ^(NSString* absolutePath, NSString* relativeName) {
        if ([relativeName.pathExtension.lowercaseString isEqualToString:@"elf"])
            block(absolutePath, [@"hostfs" stringByAppendingPathComponent:relativeName]);
    });
}

static NSArray<NSString*>* ARMSX2GameDataTokensForEntry(NSString* isoName, const GameList::Entry& entry)
{
    NSMutableOrderedSet<NSString*>* tokens = [NSMutableOrderedSet orderedSet];
    NSString* baseName = isoName.stringByDeletingPathExtension ?: isoName;
    if (baseName.length > 0)
        [tokens addObject:baseName.lowercaseString];
    if (!entry.serial.empty())
        [tokens addObject:ARMSX2NSStringFromStdString(entry.serial).lowercaseString];
    if (entry.crc != 0)
        [tokens addObject:[[NSString stringWithFormat:@"%08X", entry.crc] lowercaseString]];
    return tokens.array;
}

static NSInteger ARMSX2RemoveMatchingGeneratedFiles(NSString* directory, NSArray<NSString*>* tokens)
{
    if (directory.length == 0 || tokens.count == 0)
        return 0;

    NSFileManager* fm = [NSFileManager defaultManager];
    BOOL isDirectory = NO;
    if (![fm fileExistsAtPath:directory isDirectory:&isDirectory] || !isDirectory)
        return 0;

    NSMutableArray<NSURL*>* matches = [NSMutableArray array];
    NSURL* rootURL = [NSURL fileURLWithPath:directory isDirectory:YES];
    NSDirectoryEnumerator<NSURL*>* enumerator =
        [fm enumeratorAtURL:rootURL
 includingPropertiesForKeys:@[NSURLIsDirectoryKey]
                    options:NSDirectoryEnumerationSkipsHiddenFiles
               errorHandler:^BOOL(NSURL* url, NSError* error) {
                   NSLog(@"[ARMSX2Bridge] Game data scan skipped %@ error=%@", url.path, error.localizedDescription);
                   return YES;
               }];

    for (NSURL* url in enumerator) {
        NSString* name = url.lastPathComponent.lowercaseString;
        for (NSString* token in tokens) {
            if (token.length > 3 && [name containsString:token]) {
                [matches addObject:url];
                [enumerator skipDescendants];
                break;
            }
        }
    }

    [matches sortUsingComparator:^NSComparisonResult(NSURL* lhs, NSURL* rhs) {
        return lhs.path.length > rhs.path.length ? NSOrderedAscending : NSOrderedDescending;
    }];

    NSInteger removed = 0;
    for (NSURL* url in matches) {
        NSError* error = nil;
        if ([fm removeItemAtURL:url error:&error])
            removed++;
        else
            NSLog(@"[ARMSX2Bridge] Failed removing generated game file %@ error=%@", url.path, error.localizedDescription);
    }
    return removed;
}

@implementation ARMSX2Bridge

+ (nullable NSString *)currentISOPath {
    NSString *docsPath = [self documentsDirectory];
    NSString *iniPath = [docsPath stringByAppendingPathComponent:@"ARMSX2-iOS.ini"];
    if (![[NSFileManager defaultManager] fileExistsAtPath:iniPath])
        iniPath = [docsPath stringByAppendingPathComponent:@"PCSX2-iOS.ini"];
    // Read BootISO from INI
    FILE *f = fopen(iniPath.UTF8String, "r");
    if (!f) return nil;
    char line[512];
    bool inSection = false;
    NSString *result = nil;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "[GameISO]")) { inSection = true; continue; }
        if (line[0] == '[') { inSection = false; continue; }
        if (inSection && strstr(line, "BootISO")) {
            char *eq = strchr(line, '=');
            if (eq) {
                eq++;
                while (*eq == ' ') eq++;
                // Remove trailing newline
                char *nl = strchr(eq, '\n'); if (nl) *nl = 0;
                char *cr = strchr(eq, '\r'); if (cr) *cr = 0;
                if (strlen(eq) > 0) result = [NSString stringWithUTF8String:eq];
            }
        }
    }
    fclose(f);
    return result;
}

// Both names are the library's, so a game in a folder is not taken for another with the same file name.
+ (nullable NSString *)currentGameISOName {
    return [self discInDriveName] ?: [self currentISOPath];
}

// Unlike currentGameISOName there is no INI fallback, so an ejected drive reads as empty.
+ (nullable NSString *)discInDriveName {
    if (!VMManager::HasValidVM())
        return nil;
    NSString *path = ARMSX2NSStringFromStdString(VMManager::GetDiscPath());
    return path.length > 0 ? [self libraryNameForPath:path] : nil;
}

+ (nonnull NSString *)libraryNameForPath:(nonnull NSString *)path {
    path = path.stringByStandardizingPath;
    NSString *docs = [[self documentsDirectory].stringByStandardizingPath stringByAppendingString:@"/"];
    if (![path hasPrefix:docs])
        return path;
    NSString *name = [path substringFromIndex:docs.length];
    return [name hasPrefix:@"iso/"] ? [name substringFromIndex:4] : name;
}

+ (nonnull NSArray<NSString *> *)discNamesForGame:(nonnull NSString *)isoName {
    NSMutableArray<NSString *> *names = [NSMutableArray array];
    for (NSString *disc in ARMSX2DiscsAtPath(ARMSX2ResolveISOPath(isoName)))
        [names addObject:[self libraryNameForPath:disc]];
    return names;
}

+ (nonnull NSString *)isoDirectory {
    NSString *docsPath = [self documentsDirectory];
    NSString *isoDir = [docsPath stringByAppendingPathComponent:@"iso"];
    [[NSFileManager defaultManager] createDirectoryAtPath:isoDir withIntermediateDirectories:YES attributes:nil error:nil];
    return isoDir;
}

+ (nonnull NSString *)documentsDirectory {
    return [NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES) firstObject];
}

+ (nonnull NSArray<NSDictionary<ARMSX2GameLibraryKey, id> *> *)availableISOEntries {
    NSFileManager* fm = [NSFileManager defaultManager];
    NSMutableSet<NSString*>* seenPaths = [NSMutableSet set];
    NSMutableSet<NSString*>* listedDiscs = [NSMutableSet set];
    NSMutableArray<NSDictionary<ARMSX2GameLibraryKey, id>*>* entries = [NSMutableArray array];

    void (^addPathWithName)(NSString*, NSString*, BOOL, NSString*, BOOL) = ^(NSString* path, NSString* displayName, BOOL external, NSString* source, BOOL forceGameFile) {
        if (path.length == 0 || (!forceGameFile && !ARMSX2IsSupportedGameImageAtPath(path)))
            return;

        NSString* normalizedPath = path.stringByStandardizingPath;
        NSString* entryName = displayName.length > 0 ? displayName : normalizedPath.lastPathComponent;
        NSString* key = normalizedPath.lowercaseString;
        if ([seenPaths containsObject:key])
            return;

        NSArray<NSString*>* discs = ARMSX2DiscsAtPath(normalizedPath);
        if (discs.count == 0)
            return;
        if (![discs.firstObject isEqualToString:normalizedPath])
            [listedDiscs addObjectsFromArray:discs];

        [seenPaths addObject:key];
        [entries addObject:@{
            ARMSX2GameLibraryKeyName: entryName ?: @"",
            ARMSX2GameLibraryKeyPath: normalizedPath,
            ARMSX2GameLibraryKeyExternal: @(external),
            ARMSX2GameLibraryKeySource: source ?: (external ? @"External" : @"On My iPhone"),
            ARMSX2GameLibraryKeyDiscs: discs,
        }];
    };

    ARMSX2EnumerateGameImages([self isoDirectory], NSUIntegerMax, ^(NSString* absolutePath, NSString* relativeName) {
        addPathWithName(absolutePath, relativeName, NO, @"On My iPhone", YES);
    });
    ARMSX2EnumerateHostfsELFs([self documentsDirectory], ^(NSString* absolutePath, NSString* relativeName) {
        addPathWithName(absolutePath, relativeName, NO, @"On My iPhone", YES);
    });
    NSString* documents = [self documentsDirectory];
    for (NSString* file in [fm contentsOfDirectoryAtPath:documents error:nil])
        addPathWithName([documents stringByAppendingPathComponent:file], nil, NO, @"On My iPhone", NO);

    for (NSDictionary* record in ARMSX2ExternalGameDirectoryRecords()) {
        NSURL* directoryURL = ARMSX2ResolveExternalGameDirectoryRecord(record);
        if (!directoryURL)
            continue;
        if (ARMSX2ExternalGameRecordIsCloudProvider(record, directoryURL)) {
            NSLog(@"[ARMSX2Bridge] External game cloud provider list entry skipped path=%@", directoryURL.path);
            continue;
        }

        BOOL isDirectory = ARMSX2ExternalGameRecordIsDirectory(record, directoryURL);
        if (isDirectory && ARMSX2ExternalGameRecordScanDisabled(record, directoryURL))
            continue;

        BOOL alreadyActive = ARMSX2ExternalGameAccessAlreadyActive(directoryURL.path);
        BOOL startedAccess = alreadyActive ? NO : [directoryURL startAccessingSecurityScopedResource];

        NSString* source = [record[ARMSX2GameLibraryKeyDisplayName] isKindOfClass:NSString.class] ? record[ARMSX2GameLibraryKeyDisplayName] : directoryURL.lastPathComponent;
        if (!isDirectory) {
            addPathWithName(directoryURL.path, source, YES, source, YES);
            if (startedAccess)
                [directoryURL stopAccessingSecurityScopedResource];
            continue;
        }

        // A whole drive can be added, so this stops four folders down.
        ARMSX2EnumerateGameImages(directoryURL.path, 4, ^(NSString* absolutePath, NSString* relativeName) {
            addPathWithName(absolutePath, relativeName, YES, source, YES);
        });

        if (startedAccess)
            [directoryURL stopAccessingSecurityScopedResource];
    }

    // The playlist is the game, so its discs are not listed again.
    [entries filterUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(NSDictionary* entry, NSDictionary* bindings) {
        return ![listedDiscs containsObject:entry[ARMSX2GameLibraryKeyPath]];
    }]];
    return entries;
}

+ (BOOL)isGameImageAtPath:(nonnull NSString *)path {
    return ARMSX2IsSupportedGameImageAtPath(path);
}

+ (nonnull NSDictionary<ARMSX2GameLibraryKey, NSString *> *)gameMetadataForISO:(nonnull NSString *)isoName {
    if (isoName.length == 0)
        return @{};

    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *path = ARMSX2ResolveISOPath(isoName);
    NSString *fileName = path.length > 0 ? path.lastPathComponent : isoName.lastPathComponent;

    NSMutableDictionary<ARMSX2GameLibraryKey, NSString *> *metadata = [NSMutableDictionary dictionary];
    metadata[ARMSX2GameLibraryKeyFileTitle] = fileName.stringByDeletingPathExtension ?: fileName;

    if (![fm fileExistsAtPath:path]) {
        return metadata;
    }

    GameList::Entry entry;
    BOOL known = ARMSX2PopulateGameListEntryForISO(isoName, &entry, nil);
    // The VM knows its own disc. The serial is empty under an ELF, whose CRC is not the disc's.
    if (!known && ARMSX2PathIsRunningDisc(path)) {
        entry.serial = VMManager::GetSerialForGameSettings();
        entry.crc = VMManager::GetDiscCRC();
        entry.title = VMManager::GetTitle(false);
        known = !entry.serial.empty();
    }
    if (known) {
        NSString *title = ARMSX2NSStringFromStdString(entry.GetTitle(false));
        NSString *serial = ARMSX2NSStringFromStdString(entry.serial);
        const char *regionText = GameList::RegionToString(entry.region, false);
        NSString *region = (regionText && *regionText) ? @(regionText) : nil;
        if (!region || [region isEqualToString:@"Other"]) {
            NSString *fallbackRegion = ARMSX2RegionFallbackForSerial(entry.serial);
            if (fallbackRegion.length > 0)
                region = fallbackRegion;
        }

        if (title.length > 0)
            metadata[ARMSX2GameLibraryKeyTitle] = title;
        if (serial.length > 0)
            metadata[ARMSX2GameLibraryKeySerial] = serial;
        if (region.length > 0)
            metadata[ARMSX2GameLibraryKeyRegion] = region;
        // Empty for a disc without one, so it is not taken for a disc that could not be read.
        metadata[ARMSX2GameLibraryKeyCrc] = entry.crc != 0 ? [NSString stringWithFormat:@"%08X", entry.crc] : @"";
    } else {
        NSLog(@"[ARMSX2 iOS Covers] metadata unavailable %@", isoName);
    }

    return metadata;
}

+ (nullable NSString *)englishTitleForSerial:(nonnull NSString *)serial {
    const GameDatabaseSchema::GameEntry *game = GameDatabase::findGame(serial.UTF8String);
    return game && !game->name_en.empty() ? ARMSX2NSStringFromStdString(game->name_en) : nil;
}

+ (nullable NSString *)linkedDiscPathForELF:(nonnull NSString *)elfName {
    NSString* resolvedPath = ARMSX2ResolveISOPath(elfName);
    if (resolvedPath.length == 0)
        return nil;

    const std::string discPath = VMManager::GetDiscOverrideFromGameSettings(resolvedPath.UTF8String);
    return discPath.empty() ? nil : ARMSX2NSStringFromStdString(discPath);
}

+ (void)setLinkedDiscPath:(nullable NSString *)discPath forELF:(nonnull NSString *)elfName {
    // From the ELF file itself, as linkedDiscPathForELF does, so an open game's disc is not in the way.
    NSString* resolvedPath = ARMSX2ResolveISOPath(elfName);
    ElfObject elf;
    if (resolvedPath.length == 0 || !elf.OpenFile(resolvedPath.UTF8String, false, nullptr) || elf.GetCRC() == 0)
        return;

    FileSystem::CreateDirectoryPath(EmuFolders::GameSettings.c_str(), false);
    INISettingsInterface si(VMManager::GetGameSettingsPath(std::string_view(), elf.GetCRC()));
    si.Load();

    NSString* trimmed = [ARMSX2DiscsAtPath(discPath).firstObject stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if (trimmed.length > 0)
    {
        NSString* root = [ARMSX2NSStringFromStdString(EmuFolders::DataRoot).stringByStandardizingPath stringByAppendingString:@"/"];
        NSString* full = trimmed.stringByStandardizingPath;
        NSString* rel = [full hasPrefix:root] ? [full substringFromIndex:root.length] : trimmed;
        si.SetStringValue("EmuCore", "DiscPath", rel.UTF8String);
    }
    else
    {
        si.DeleteValue("EmuCore", "DiscPath");
    }

    si.Save();
}

+ (nonnull NSString *)clearCacheForISO:(nonnull NSString *)isoName {
    GameList::Entry entry;
    NSString* resolvedPath = nil;
    if (!ARMSX2PopulateGameListEntryForISO(isoName, &entry, &resolvedPath) || entry.crc == 0) {
        NSLog(@"[ARMSX2Bridge] Clear cache unavailable for %@ path=%@", isoName, resolvedPath ?: @"");
        return @"Cache not cleared: game identity was not found.";
    }

    NSArray<NSString*>* tokens = ARMSX2GameDataTokensForEntry(isoName, entry);
    NSInteger removed = 0;
    removed += ARMSX2RemoveMatchingGeneratedFiles(ARMSX2NSStringFromStdString(EmuFolders::Cache), tokens);
    removed += ARMSX2RemoveMatchingGeneratedFiles(NSTemporaryDirectory(), tokens);

    NSLog(@"[ARMSX2Bridge] Clear cache iso=%@ serial=%@ crc=%08X removed=%ld",
          isoName, ARMSX2NSStringFromStdString(entry.serial), entry.crc, (long)removed);
    return [NSString stringWithFormat:@"Cleared %ld generated cache item%@ for %@.",
            (long)removed, removed == 1 ? @"" : @"s", isoName.stringByDeletingPathExtension ?: isoName];
}

+ (nonnull NSString *)deleteGameDataForISO:(nonnull NSString *)isoName {
    NSInteger removed = 0;
    BOOL found = NO;
    auto removePath = [&removed](const std::string& path) {
        if (path.empty() || !FileSystem::FileExists(path.c_str()))
            return;
        if (FileSystem::DeleteFilePath(path.c_str()))
            removed++;
    };

    for (NSString* disc in ARMSX2DiscsAtPath(ARMSX2ResolveISOPath(isoName))) {
        GameList::Entry entry;
        if (!ARMSX2PopulateGameListEntryForISO(disc, &entry, nil) || entry.crc == 0)
            continue;
        found = YES;

        for (s32 slot = VMManager::SAVESTATE_SLOT_AUTOSAVE; slot <= VMManager::NUM_SAVE_STATE_SLOTS; slot++) {
            const std::string path = VMManager::GetSaveStateFileName(entry.serial.c_str(), entry.crc, slot);
            removePath(path);
            removePath(path + ".backup");
            removePath(ARMSX2HeldPath(path));
            removePath(ARMSX2HeldPath(path + ".backup"));
        }

        removePath(Patch::GetPnachFilename(entry.serial, entry.crc, true));
        removePath(Patch::GetPnachFilename(entry.serial, entry.crc, false));
        removePath(ARMSX2PerGameSettingsPath(entry.serial, entry.crc));

        NSArray<NSString*>* tokens = ARMSX2GameDataTokensForEntry([self libraryNameForPath:disc], entry);
        removed += ARMSX2RemoveMatchingGeneratedFiles(ARMSX2NSStringFromStdString(EmuFolders::Cache), tokens);
        removed += ARMSX2RemoveMatchingGeneratedFiles(NSTemporaryDirectory(), tokens);
    }

    NSLog(@"[ARMSX2Bridge] Delete game data iso=%@ found=%d removed=%ld", isoName, found ? 1 : 0, (long)removed);
    if (!found)
        return @"Game data was not deleted: game identity was not found.";
    return [NSString stringWithFormat:@"Deleted %ld game-data item%@ for %@. Memory card contents were left intact.",
            (long)removed, removed == 1 ? @"" : @"s", isoName.stringByDeletingPathExtension ?: isoName];
}

+ (BOOL)deleteISO:(nonnull NSString *)isoName deleteGameData:(BOOL)deleteGameData {
    NSString* isoPath = ARMSX2ResolveISOPath(isoName);
    if (isoPath.length == 0)
        return NO;

    if (deleteGameData)
        [self deleteGameDataForISO:isoName];

    NSError* error = nil;
    BOOL removed = [[NSFileManager defaultManager] removeItemAtPath:isoPath error:&error];
    NSLog(@"[ARMSX2Bridge] Delete ISO iso=%@ path=%@ result=%d error=%@",
          isoName, isoPath, removed ? 1 : 0, error.localizedDescription ?: @"");
    return removed;
}

+ (void)changeDiscToISO:(nonnull NSString *)isoName completion:(nullable ARMSX2SaveStateCompletion)completion {
    ARMSX2SaveStateCompletion callback = [completion copy];
    NSString* isoPath = ARMSX2ResolveISOPath(isoName);
    if (!isoPath || !VMManager::HasValidVM()) {
        NSLog(@"[ARMSX2Bridge] ChangeDisc rejected iso=%@ path=%@ validVM=%d", isoName, isoPath ?: @"", VMManager::HasValidVM() ? 1 : 0);
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(NO); });
        return;
    }

    const std::string nativePath(isoPath.UTF8String ?: "");
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        bool ejectResult = false;
        bool result = false;
        u32 crc = 0;
        Host::RunOnCPUThread([&ejectResult, &crc]() {
            crc = VMManager::GetCurrentCRC();
            ejectResult = VMManager::HasValidVM() && VMManager::ChangeDisc(CDVD_SourceType::NoDisc, {});
        }, true);

        [NSThread sleepForTimeInterval:1.25];

        // The game can be stopped, or replaced, during the wait. Its program keeps its CRC without a disc.
        Host::RunOnCPUThread([nativePath, crc, &result]() {
            result = VMManager::HasValidVM() && VMManager::GetCurrentCRC() == crc &&
                VMManager::ChangeDisc(CDVD_SourceType::Iso, nativePath);
        }, true);

        if (result && ARMSX2HasBaseSettings()) {
            Host::SetBaseStringSettingValue("GameISO", "BootISO", isoName.UTF8String);
            Host::CommitBaseSettingChanges();
        }

        ARMSX2_PostRuntimeMenuStateChanged();
        NSLog(@"[ARMSX2Bridge] ChangeDisc iso=%@ ejectResult=%d result=%d", isoName, ejectResult ? 1 : 0, result ? 1 : 0);
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(result ? YES : NO); });
    });
}

+ (void)ejectDiscWithCompletion:(nullable ARMSX2SaveStateCompletion)completion {
    ARMSX2SaveStateCompletion callback = [completion copy];
    if (!VMManager::HasValidVM()) {
        NSLog(@"[ARMSX2Bridge] EjectDisc rejected validVM=0");
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(NO); });
        return;
    }

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        bool result = false;
        Host::RunOnCPUThread([&result]() {
            result = VMManager::HasValidVM() && VMManager::ChangeDisc(CDVD_SourceType::NoDisc, {});
        }, true);

        ARMSX2_PostRuntimeMenuStateChanged();
        NSLog(@"[ARMSX2Bridge] EjectDisc result=%d", result ? 1 : 0);
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(result ? YES : NO); });
    });
}

#pragma mark - ISO boot

+ (BOOL)canResolveISO:(nonnull NSString *)isoName {
    return ARMSX2ResolveISOPath(isoName).length > 0 ? YES : NO;
}

+ (void)bootISO:(nonnull NSString *)isoName ofGame:(nonnull NSString *)game {
    if (!ARMSX2HasBaseSettings()) {
        std::fprintf(stderr, "@@BOOT_SET_ISO@@ status=no_settings input=\"%s\"\n", isoName ? isoName.UTF8String : "");
        std::fflush(stderr);
        return;
    }
    ARMSX2FlushINISave(); // persist deferred base-setting writes before booting
    NSString* resolvedPath = ARMSX2ResolveISOPath(isoName);
    NSString* bootValue = isoName.isAbsolutePath ? (resolvedPath ?: isoName) : isoName;
    if (bootValue.isAbsolutePath) {
        BOOL accessActive = ARMSX2StartExternalGameDirectoryAccessForPathSafe(bootValue);
        NSLog(@"[ARMSX2Bridge] bootISO external access path=%@ active=%d", bootValue, accessActive ? 1 : 0);
    }
    std::fprintf(stderr, "@@BOOT_SET_ISO@@ input=\"%s\" boot=\"%s\" resolved=\"%s\" resolved_exists=%d absolute=%d\n",
        isoName ? isoName.UTF8String : "", bootValue ? bootValue.UTF8String : "", resolvedPath ? resolvedPath.UTF8String : "",
        resolvedPath.length > 0 ? 1 : 0, bootValue.isAbsolutePath ? 1 : 0);
    std::fflush(stderr);
    bool fastBoot = false;
    ARMSX2EditBaseSettings([&](SettingsInterface& si) {
        si.SetStringValue("GameISO", "BootISO", bootValue.UTF8String);
        si.SetStringValue("GameISO", "BootGame", game.UTF8String);
        fastBoot = si.GetBoolValue("GameISO", "FastBoot", si.GetBoolValue("EmuCore", "EnableFastBoot", false));
        si.SetBoolValue("GameISO", "FastBoot", fastBoot);
        si.SetBoolValue("EmuCore", "EnableFastBoot", fastBoot);
    });
    Host::CommitBaseSettingChanges();
    std::fprintf(stderr, "@@BOOT_FASTBOOT_SET@@ value=%d source=settings\n", fastBoot ? 1 : 0);
    std::fflush(stderr);
}

#pragma mark - Favorites

+ (BOOL)isFavorite:(nonnull NSString *)isoName {
    if (!ARMSX2HasBaseSettings()) return NO;
    return Host::GetBaseBoolSettingValue("Favorites", isoName.UTF8String, false);
}

+ (void)setFavorite:(nonnull NSString *)isoName favorite:(BOOL)favorite {
    if (!ARMSX2HasBaseSettings()) return;
    Host::SetBaseBoolSettingValue("Favorites", isoName.UTF8String, favorite);
    Host::CommitBaseSettingChanges();
}

@end
