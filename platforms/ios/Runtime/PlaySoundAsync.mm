// PlaySoundAsync.mm — achievement sound playback.

#import <Foundation/Foundation.h>
#import <AVFoundation/AVFoundation.h>

#include "pcsx2/Host.h"

// AVAudioPlayer.delegate is weak and the player is not otherwise retained, so the
// delegate strongly owns its player for the duration of playback.
@interface ARMSX2AchievementSoundDelegate : NSObject <AVAudioPlayerDelegate>
@property(nonatomic, strong) AVAudioPlayer* player;
@end

static NSMutableSet<ARMSX2AchievementSoundDelegate*>* ARMSX2ActiveAchievementSoundDelegates() {
    static NSMutableSet* set;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ set = [[NSMutableSet alloc] init]; });
    return set;
}

static dispatch_queue_t ARMSX2AchievementSoundQueue() {
    static dispatch_queue_t queue;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        queue = dispatch_queue_create("armsx2.achievement.sound", DISPATCH_QUEUE_SERIAL);
    });
    return queue;
}

@implementation ARMSX2AchievementSoundDelegate
- (void)audioPlayerDidFinishPlaying:(AVAudioPlayer*)player successfully:(BOOL)flag {
    // The active-delegate set is mutated exclusively from this serial queue, so add
    // and remove hop on via dispatch_async instead of taking a lock.
    dispatch_async(ARMSX2AchievementSoundQueue(), ^{
        self.player = nil;
        [ARMSX2ActiveAchievementSoundDelegates() removeObject:self];
    });
}
@end

#ifdef ARMSX2_PS2_MODE
// The player's own sound for an unlock: the one file in Documents/unlock-sound, chosen in PS2 Mode. Not
// by a path in the settings, which an update of the app would break.
static NSURL* ARMSX2OwnUnlockSound() {
    NSURL* documents = [NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
    return [NSFileManager.defaultManager contentsOfDirectoryAtURL:[documents URLByAppendingPathComponent:@"unlock-sound"]
        includingPropertiesForKeys:nil options:NSDirectoryEnumerationSkipsHiddenFiles error:nil].firstObject;
}
#endif

#pragma mark - PlaySoundAsync
namespace Common {
bool PlaySoundAsync(const char* path) {
    if (!path || path[0] == '\0')
        return false;

    NSString* nspath = [[NSString alloc] initWithUTF8String:path];
    if (![[NSFileManager defaultManager] fileExistsAtPath:nspath])
        return false;

    NSURL* url = [NSURL fileURLWithPath:nspath];
#ifdef ARMSX2_PS2_MODE
    if ([nspath.lastPathComponent isEqualToString:@"unlock.wav"])
        url = ARMSX2OwnUnlockSound() ?: url;
#endif
    const float volume = Host::GetBaseIntSettingValue("ARMSX2iOS/UI", "AchievementSoundVolume", 100) / 100.0f;
    dispatch_async(ARMSX2AchievementSoundQueue(), ^{
        NSError* error = nil;
        AVAudioPlayer* player = [[AVAudioPlayer alloc] initWithContentsOfURL:url error:&error];
        if (!player || error) {
            return;
        }
        ARMSX2AchievementSoundDelegate* delegate = [[ARMSX2AchievementSoundDelegate alloc] init];
        player.delegate = delegate;
        player.volume = volume;
        delegate.player = player;
        [ARMSX2ActiveAchievementSoundDelegates() addObject:delegate];
        [player prepareToPlay];
        [player play];
    });
    return true;
}
}
