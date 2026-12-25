// ARMSX2DiscReader.mm — a game's disc image, read through the core's own readers
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2BridgeInternal.h"

// PS2 Mode's only.
#ifdef ARMSX2_PS2_MODE
#include "CDVD/IsoFileFormats.h"
#include "common/Error.h"

@implementation ARMSX2DiscReader {
    // Its own, as the running game and the library's scans share the core's.
    InputIsoFile _iso;
}

- (nullable instancetype)initWithPath:(nonnull NSString *)path {
    if (!(self = [super init]))
        return nil;
    if (path.isAbsolutePath)
        ARMSX2StartExternalGameDirectoryAccessForPathSafe(path);
    Error error;
    if (!_iso.Open(path.fileSystemRepresentation, &error) || _iso.GetType() == ISOTYPE_AUDIO)
        return nil;
    return self;
}

- (nonnull NSData *)readSectors:(NSInteger)count from:(NSInteger)sector {
    NSMutableData* data = [NSMutableData data];
    // Each sector lands as the drive gives it, its data after 24 bytes of header.
    u8 raw[2456];
    for (NSInteger lsn = MAX(sector, 0); lsn < sector + count && lsn < static_cast<NSInteger>(_iso.GetBlockCount()); lsn++) {
        // The image's last sector can be short.
        memset(raw, 0, sizeof(raw));
        if (_iso.ReadSync(raw, static_cast<uint>(lsn)) <= 0)
            break;
        [data appendBytes:raw + 24 length:2048];
    }
    return data;
}

@end
#endif
