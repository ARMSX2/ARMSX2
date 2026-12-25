// ARMSX2VideoShader.h — a RetroArch preset over a video's pictures
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#import <Metal/Metal.h>

/// A .slangp preset drawing one texture into another, with the library the games' shader chain uses.
NS_SWIFT_SENDABLE
@interface ARMSX2VideoShader : NSObject
/// Builds the preset, which can take seconds: never on the main thread. `parameters` are the player's own
/// settings for it by name. Nil when it will not build, or in a build without the library.
- (nullable instancetype)initWithPreset:(nonnull NSString *)path parameters:(nonnull NSDictionary<NSString *, NSNumber *> *)parameters
                                  queue:(nonnull id<MTLCommandQueue>)queue;
- (nonnull instancetype)init NS_UNAVAILABLE;
/// Draws `source` across `target`, with no encoder open on `commands`. NO when the preset can't run.
- (BOOL)encodeInto:(nonnull id<MTLCommandBuffer>)commands source:(nonnull id<MTLTexture>)source target:(nonnull id<MTLTexture>)target
    NS_SWIFT_NAME(encode(into:source:target:));
@end
