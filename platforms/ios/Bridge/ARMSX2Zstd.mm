// ARMSX2Zstd.mm — small zstd files, unpacked in memory
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2BridgeInternal.h"

// PS2 Mode's only.
#ifdef ARMSX2_PS2_MODE
#include <zstd.h>

@implementation ARMSX2Zstd

+ (nullable NSData *)decompress:(nonnull NSData *)data limit:(NSInteger)limit {
    // An unknown size and a damaged header are the two highest values, so past any limit.
    const unsigned long long size = ZSTD_getFrameContentSize(data.bytes, data.length);
    if (size > static_cast<unsigned long long>(MAX(limit, 0)))
        return nil;
    NSMutableData* unpacked = [NSMutableData dataWithLength:static_cast<NSUInteger>(size)];
    const size_t written = ZSTD_decompress(unpacked.mutableBytes, unpacked.length, data.bytes, data.length);
    return written == size ? unpacked : nil;
}

@end
#endif
