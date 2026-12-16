// ARMSX2Bridge+Chd.mm — converting game images to CHD
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2BridgeInternal.h"

#include "pcsx2/CDVD/ChdWriter.h"
#include "pcsx2/Host.h"
#include "common/SettingsInterface.h"

NSString* const ARMSX2ChdErrorDomain = @"ARMSX2ChdConvert";

static ChdWriter::Options ARMSX2ChdOptions(ARMSX2ChdCompression compression, NSInteger threads)
{
    ChdWriter::Options options;
    options.compression = compression == ARMSX2ChdCompressionSmallest ? ChdWriter::Compression::Smallest : ChdWriter::Compression::FastLoading;
    options.threads = static_cast<u32>(std::max<NSInteger>(threads, 0));
    return options;
}

static void ARMSX2OpenGameFolderAccess(NSString* path)
{
    if (path.isAbsolutePath)
        ARMSX2StartExternalGameDirectoryAccessForPathSafe(path);
}

@implementation ARMSX2Bridge (Chd)

+ (nonnull NSString *)chdPathForGameAtPath:(nonnull NSString *)path {
    NSString* stem = path.lastPathComponent.stringByDeletingPathExtension;
    // "Game.iso.gz" becomes "Game.chd", like the cover lookup's nested disc stem.
    if ([path.pathExtension caseInsensitiveCompare:@"gz"] == NSOrderedSame && stem.pathExtension.length > 0)
        stem = stem.stringByDeletingPathExtension;
    return [[path.stringByDeletingLastPathComponent stringByAppendingPathComponent:stem] stringByAppendingPathExtension:@"chd"];
}

+ (unsigned long long)estimateChdBytesForGameAtPath:(nonnull NSString *)path compression:(ARMSX2ChdCompression)compression {
    ARMSX2OpenGameFolderAccess(path);
    return ChdWriter::EstimateImage(path.fileSystemRepresentation, ARMSX2ChdOptions(compression, 1));
}

+ (nullable NSString *)convertGameAtPath:(nonnull NSString *)path
                             compression:(ARMSX2ChdCompression)compression
                                 threads:(NSInteger)threads
                                progress:(nullable BOOL (^)(ARMSX2ChdPhase phase, double fraction))progress
                                   error:(NSError * _Nullable * _Nullable)error {
    ARMSX2OpenGameFolderAccess(path);
    NSString* outPath = [self chdPathForGameAtPath:path];
    auto fail = [&](ARMSX2ChdError code, NSString* message) -> NSString* {
        NSLog(@"[ARMSX2 CHD] convert failed path=%@ code=%ld %@", path, static_cast<long>(code), message);
        if (error)
            *error = [NSError errorWithDomain:ARMSX2ChdErrorDomain code:code userInfo:@{NSLocalizedDescriptionKey: message}];
        return nil;
    };
    if ([[NSFileManager defaultManager] fileExistsAtPath:outPath])
        return fail(ARMSX2ChdErrorExists, [NSString stringWithFormat:@"%@ already exists.", outPath.lastPathComponent]);

    const ChdWriter::ProgressFn progressFn = [progress](ChdWriter::Phase phase, u64 done, u64 total) -> bool {
        if (!progress)
            return true;
        const double fraction = total ? static_cast<double>(done) / static_cast<double>(total) : 0.0;
        return progress(phase == ChdWriter::Phase::Checking ? ARMSX2ChdPhaseChecking : ARMSX2ChdPhaseCompressing, fraction);
    };
    const ChdWriter::Result result = ChdWriter::ConvertImage(path.fileSystemRepresentation, outPath.fileSystemRepresentation,
        ARMSX2ChdOptions(compression, threads), progressFn);
    if (result.cancelled)
        return fail(ARMSX2ChdErrorCancelled, @"Cancelled.");
    if (result.out_of_space)
        return fail(ARMSX2ChdErrorNoSpace, @"Not enough storage.");
    if (!result.ok)
        return fail(ARMSX2ChdErrorFailed, ARMSX2NSStringFromStdString(result.error));
    NSLog(@"[ARMSX2 CHD] converted %@ -> %@ bytes=%llu", path, outPath, static_cast<unsigned long long>(result.output_bytes));
    return outPath;
}

+ (BOOL)deleteGameFileAtPath:(nonnull NSString *)path error:(NSError * _Nullable * _Nullable)error {
    ARMSX2OpenGameFolderAccess(path);
    if (![[NSFileManager defaultManager] removeItemAtPath:path error:error])
        return NO;
    // A GZ game leaves the index it was read through beside it.
    [[NSFileManager defaultManager] removeItemAtPath:[path stringByAppendingString:@".pindex.tmp"] error:nil];
    return YES;
}

+ (void)copyFavoriteFrom:(nonnull NSString *)oldKey to:(nonnull NSString *)newKey {
    if (!ARMSX2HasBaseSettings() || [oldKey isEqualToString:newKey])
        return;
    const std::string from(oldKey.UTF8String);
    const std::string to(newKey.UTF8String);
    bool changed = false;
    ARMSX2EditBaseSettings([&](SettingsInterface& si) {
        if (si.GetBoolValue("Favorites", from.c_str(), false))
        {
            si.SetBoolValue("Favorites", to.c_str(), true);
            changed = true;
        }
    });
    if (changed)
        Host::CommitBaseSettingChanges();
}

+ (void)moveGameKeyFrom:(nonnull NSString *)oldKey to:(nonnull NSString *)newKey {
    if (!ARMSX2HasBaseSettings() || [oldKey isEqualToString:newKey])
        return;
    const std::string from(oldKey.UTF8String);
    const std::string to(newKey.UTF8String);
    ARMSX2EditBaseSettings([&](SettingsInterface& si) {
        if (si.GetBoolValue("Favorites", from.c_str(), false))
            si.SetBoolValue("Favorites", to.c_str(), true);
        si.DeleteValue("Favorites", from.c_str());
        if (si.GetStringValue("GameISO", "BootISO", "") == from)
            si.SetStringValue("GameISO", "BootISO", to.c_str());
        if (si.GetStringValue("ARMSX2iOS/Boot", "LastGame", "") == from)
            si.SetStringValue("ARMSX2iOS/Boot", "LastGame", to.c_str());
    });
    Host::CommitBaseSettingChanges();
}

@end
