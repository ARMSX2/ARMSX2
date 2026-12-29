// ARMSX2Media.h — FFmpeg for the films and songs iOS itself does not play
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#import <Metal/Metal.h>
#import <UIKit/UIKit.h>

typedef NS_ENUM(NSInteger, ARMSX2FilmState) {
    ARMSX2FilmStatePlaying,
    ARMSX2FilmStatePaused,
    ARMSX2FilmStateEnded,
    ARMSX2FilmStateFailed,
};

/// A film playing: its own threads decode it, put its pictures out on time and play its sound.
NS_SWIFT_SENDABLE
@interface ARMSX2Film : NSObject
/// Opens and plays `path` from `start` seconds, its sound in the first of `languages` (ISO 639 codes, comma
/// separated) it has. Reads the file's index, so never on the main thread. Nil when nothing in it plays,
/// or in a build without FFmpeg.
- (nullable instancetype)initWithPath:(nonnull NSString *)path start:(double)start languages:(nonnull NSString *)languages
                               device:(nonnull id<MTLDevice>)device;
- (nonnull instancetype)init NS_UNAVAILABLE;
- (void)play;
- (void)pause;
- (void)seekTo:(double)seconds NS_SWIFT_NAME(seek(to:));
/// Quiet at once; the rest is let go off the main thread. Nothing else may be asked of it after.
- (void)close;
/// The picture that is due, when it is another than the last.
- (nullable id<MTLTexture>)nextPicture;
@property (nonatomic, readonly) ARMSX2FilmState state;
/// The system would not start the sound, as in a call; it stays paused.
@property (nonatomic, readonly) BOOL isHeld;
@property (nonatomic, readonly) double position;
@property (nonatomic, readonly) double duration;
/// The picture's shape on screen, in pixels of its own height.
@property (nonatomic, readonly) CGSize size;
@property (nonatomic) float volume;
@end

/// All of it reads files: never on the main thread.
@interface ARMSX2Media : NSObject
/// Whether this build has FFmpeg.
@property (class, nonatomic, readonly) BOOL isAvailable;
/// The song at `path` as a 16-bit stereo WAV at `output`.
+ (BOOL)decodeSong:(nonnull NSString *)path to:(nonnull NSString *)output;
/// A song's own title and track number as its tags have them, "" where they have none; nil when it can't be read.
+ (nullable NSArray<NSString *> *)tagsOf:(nonnull NSString *)path NS_SWIFT_NAME(tags(of:));
/// How many sound streams the film at `path` has.
+ (NSInteger)soundsIn:(nonnull NSString *)path NS_SWIFT_NAME(sounds(in:));
/// A picture from a tenth of the way into the film at `path`, `width` wide.
+ (nullable UIImage *)pictureFrom:(nonnull NSString *)path width:(NSInteger)width NS_SWIFT_NAME(picture(from:width:));
@end
