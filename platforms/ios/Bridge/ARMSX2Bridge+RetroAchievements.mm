// ARMSX2Bridge+RetroAchievements.mm — RetroAchievements state, login, toggles and toasts
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2BridgeInternal.h"

#include "Achievements.h"
#include "pcsx2/Host.h"
#include "pcsx2/INISettingsInterface.h"
#include "common/Error.h"

#include <algorithm>

#include "IOSRuntime.h"

extern "C" void ARMSX2_PostRetroAchievementsStateChanged(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        [[NSNotificationCenter defaultCenter] postNotificationName:ARMSX2RetroAchievementsStateChanged object:nil];
    });
}

extern "C" void ARMSX2_PostRetroAchievementsNotification(const char* title, const char* message,
    const char* badgePath, float duration)
{
    NSString* titleString = title ? [NSString stringWithUTF8String:title] : nil;
    if (titleString.length == 0)
        return;

    NSString* messageString = message ? [NSString stringWithUTF8String:message] : nil;
    NSString* badgePathString = badgePath ? [NSString stringWithUTF8String:badgePath] : nil;
    if (!messageString)
        messageString = @"";
    if (!badgePathString)
        badgePathString = @"";

    // A non-positive duration means "use the SwiftUI default"; the key is omitted so the
    // receiver falls back to its own configured display time.
    NSNumber* durationNumber = (duration > 0.0f) ? @(duration) : nil;

    dispatch_async(dispatch_get_main_queue(), ^{
        ARMSX2RetroAchievementsToastInfo* toast = [[ARMSX2RetroAchievementsToastInfo alloc] init];
        toast.title = titleString;
        toast.message = messageString;
        toast.badgePath = badgePathString;
        toast.duration = durationNumber != nil ? durationNumber.doubleValue : 0.0;
        s_pendingRetroAchievementsNotification = toast;

        [[NSNotificationCenter defaultCenter] postNotificationName:ARMSX2RetroAchievementsNotification
                                                           object:nil];
    });
}

extern "C" void ARMSX2_PostRetroAchievementsIndicatorsChanged(void)
{
    // A leaderboard timer changes every frame; ten redraws a second keep it readable.
    static std::atomic<bool> s_pending{false};
    if (s_pending.exchange(true))
        return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        s_pending = false;
        [[NSNotificationCenter defaultCenter] postNotificationName:ARMSX2RetroAchievementsIndicatorsChanged object:nil];
    });
}

extern "C" void ARMSX2_FlushRetroAchievementsInBackground(void)
{
    // Also without a client: unlocks of an earlier one can still be on their way. With nothing left the flush returns at once.
    __block UIBackgroundTaskIdentifier task = UIBackgroundTaskInvalid;
    void (^end)(void) = ^{
        if (task == UIBackgroundTaskInvalid)
            return;
        [UIApplication.sharedApplication endBackgroundTask:task];
        task = UIBackgroundTaskInvalid;
    };
    task = [UIApplication.sharedApplication beginBackgroundTaskWithName:@"RetroAchievements" expirationHandler:end];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        if (!Achievements::FlushPendingRequests(20.0f))
            NSLog(@"[ARMSX2Bridge] RetroAchievements requests still pending when the app went to sleep");
        dispatch_async(dispatch_get_main_queue(), end);
    });
}

static NSArray<NSDictionary<ARMSX2RAStateKey, id> *> *ARMSX2IndicatorArray(const std::vector<Achievements::OverlayIndicator>& list)
{
    NSMutableArray<NSDictionary<ARMSX2RAStateKey, id> *> *result = [NSMutableArray arrayWithCapacity:list.size()];
    for (const Achievements::OverlayIndicator& i : list) {
        [result addObject:@{
            ARMSX2RAStateKeyId: @(i.id),
            ARMSX2RAStateKeyTitle: ARMSX2NSStringFromStdString(i.title),
            ARMSX2RAStateKeyText: ARMSX2NSStringFromStdString(i.text),
            ARMSX2RAStateKeyBadgePath: ARMSX2NSStringFromStdString(i.badge_path),
        }];
    }
    return result;
}

static dispatch_queue_t ARMSX2RetroAchievementsQueue()
{
    static dispatch_queue_t queue;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        queue = dispatch_queue_create("org.armsx2.ios.retroachievements", DISPATCH_QUEUE_SERIAL);
    });
    return queue;
}

static constexpr bool ARMSX2RetroAchievementsAvailable = true;
static constexpr bool ARMSX2RetroAchievementsHardcoreAvailable = true;

static NSString* ARMSX2RetroAchievementsUnavailableMessage()
{
    return @"RetroAchievements is temporarily unavailable in this build.";
}

static void ARMSX2SaveBaseSettingBool(const char* section, const char* key, bool value);

static void ARMSX2ForceRetroAchievementsHardcoreOff()
{
    Pcsx2Config::AchievementsOptions old_config = EmuConfig.Achievements;
    EmuConfig.Achievements.HardcoreMode = false;
    ARMSX2SaveBaseSettingBool("Achievements", "ChallengeMode", false);

    if (Achievements::IsActive())
        Achievements::UpdateSettings(old_config);
}

static bool ARMSX2EnsureAchievementsClientInitialized()
{
    if (!EmuConfig.Achievements.Enabled)
        return false;

    if (!Achievements::IsActive())
        return Achievements::Initialize();

    return true;
}

static void ARMSX2SaveBaseSettingBool(const char* section, const char* key, bool value)
{
    if (!ARMSX2HasBaseSettings())
        return;
    Host::SetBaseBoolSettingValue(section, key, value);
    Host::CommitBaseSettingChanges();
}

static void ARMSX2UpdateAchievementsSettings(void (^mutate)())
{
    Pcsx2Config::AchievementsOptions old_config = EmuConfig.Achievements;
    mutate();
    Achievements::UpdateSettings(old_config);
    ARMSX2_PostRetroAchievementsStateChanged();
}

@implementation ARMSX2Bridge (RetroAchievements)

+ (nonnull NSDictionary<ARMSX2RAStateKey, id> *)retroAchievementsState {
    if (!ARMSX2RetroAchievementsHardcoreAvailable && EmuConfig.Achievements.HardcoreMode)
        ARMSX2ForceRetroAchievementsHardcoreOff();

    std::string username;
    std::string displayName;
    std::string avatarPath;
    std::string gameTitle;
    std::string richPresence;
    std::string gameIconPath;
    std::string gameIconURL;
    bool loggedIn = false;
    bool hasGame = false;
    bool active = false;
    bool hardcoreActive = false;
    bool hasAchievements = false;
    bool hasLeaderboards = false;
    bool hasRichPresence = false;
    u32 gameId = 0;
    u32 points = 0;
    u32 softcorePoints = 0;
    u32 unreadMessages = 0;
    u32 unlockedAchievements = 0;
    u32 totalAchievements = 0;
    u32 unlockedPoints = 0;
    u32 totalPoints = 0;
    const std::string savedUsernameValue = ARMSX2HasBaseSettings() ?
        Host::GetBaseStringSettingValue("Achievements", "Username") : std::string();
    const bool savedUsername = !savedUsernameValue.empty();
    const bool savedToken = !Host::GetStringSettingValue("Achievements", "Token").empty();

    Achievements::UserStats userStats;
    Achievements::GameStats gameStats;
    const bool haveUserStats = Achievements::GetCurrentUserStats(&userStats);
    const bool haveGameStats = Achievements::GetCurrentGameStats(&gameStats);

    {
        auto lock = Achievements::GetLock();
        active = Achievements::IsActive();
        if (haveUserStats) {
            username = userStats.username;
            displayName = userStats.display_name;
            avatarPath = userStats.avatar_path;
            points = userStats.points;
            softcorePoints = userStats.softcore_points;
            unreadMessages = userStats.unread_messages;
            loggedIn = !username.empty();
        } else if (active) {
            if (const char* loggedInUser = Achievements::GetLoggedInUserName()) {
                username = loggedInUser;
                displayName = username;
                loggedIn = !username.empty();
            }
        }
        if (active && loggedIn && avatarPath.empty())
            avatarPath = Achievements::GetLoggedInUserBadgePath();
        hasGame = Achievements::HasActiveGame();
        if (haveGameStats) {
            hasGame = true;
            gameTitle = gameStats.title;
            richPresence = gameStats.rich_presence;
            gameIconPath = gameStats.icon_path;
            gameIconURL = gameStats.icon_url;
            gameId = gameStats.game_id;
            unlockedAchievements = gameStats.unlocked_achievements;
            totalAchievements = gameStats.total_achievements;
            unlockedPoints = gameStats.unlocked_points;
            totalPoints = gameStats.total_points;
            hasAchievements = gameStats.has_achievements;
            hasLeaderboards = gameStats.has_leaderboards;
            hasRichPresence = gameStats.has_rich_presence;
        } else if (hasGame) {
            gameTitle = Achievements::GetGameTitle();
            richPresence = Achievements::GetRichPresenceString();
            gameIconURL = Achievements::GetGameIconURL();
            gameId = Achievements::GetGameID();
            hasAchievements = Achievements::HasAchievements();
            hasLeaderboards = Achievements::HasLeaderboards();
            hasRichPresence = Achievements::HasRichPresence();
        }
        hardcoreActive = Achievements::IsHardcoreModeActive();
    }

    const bool savedLogin = savedUsername && savedToken;
    const bool loginPending = EmuConfig.Achievements.Enabled && active && !loggedIn && savedLogin;
    if (username.empty() && savedUsername) {
        username = savedUsernameValue;
        displayName = savedUsernameValue;
    }

    return @{
        ARMSX2RAStateKeySupported: @(ARMSX2RetroAchievementsAvailable),
        ARMSX2RAStateKeyHardcoreSupported: @(ARMSX2RetroAchievementsHardcoreAvailable),
        ARMSX2RAStateKeyUnavailableMessage: ARMSX2RetroAchievementsUnavailableMessage(),
        ARMSX2RAStateKeyEnabled: @(EmuConfig.Achievements.Enabled),
        ARMSX2RAStateKeyActive: @(active),
        ARMSX2RAStateKeyLoggedIn: @(loggedIn),
        ARMSX2RAStateKeySavedLogin: @(savedLogin),
        ARMSX2RAStateKeyLoginPending: @(loginPending),
        ARMSX2RAStateKeyUsername: ARMSX2NSStringFromStdString(username),
        ARMSX2RAStateKeyDisplayName: ARMSX2NSStringFromStdString(displayName.empty() ? username : displayName),
        ARMSX2RAStateKeyAvatarPath: ARMSX2NSStringFromStdString(avatarPath),
        ARMSX2RAStateKeyPoints: @(points),
        ARMSX2RAStateKeySoftcorePoints: @(softcorePoints),
        ARMSX2RAStateKeyUnreadMessages: @(unreadMessages),
        ARMSX2RAStateKeyHardcorePreference: @(EmuConfig.Achievements.HardcoreMode),
        ARMSX2RAStateKeyHardcoreActive: @(hardcoreActive),
        ARMSX2RAStateKeyNotifications: @(EmuConfig.Achievements.Notifications),
        ARMSX2RAStateKeyLeaderboardNotifications: @(EmuConfig.Achievements.LeaderboardNotifications),
        ARMSX2RAStateKeyOverlays: @(EmuConfig.Achievements.Overlays),
        ARMSX2RAStateKeyHasActiveGame: @(hasGame),
        ARMSX2RAStateKeyGameTitle: ARMSX2NSStringFromStdString(gameTitle),
        ARMSX2RAStateKeyRichPresence: ARMSX2NSStringFromStdString(richPresence),
        ARMSX2RAStateKeyGameIconPath: ARMSX2NSStringFromStdString(gameIconPath),
        ARMSX2RAStateKeyGameIconURL: ARMSX2NSStringFromStdString(gameIconURL),
        ARMSX2RAStateKeyUnlockedAchievements: @(unlockedAchievements),
        ARMSX2RAStateKeyTotalAchievements: @(totalAchievements),
        ARMSX2RAStateKeyUnlockedPoints: @(unlockedPoints),
        ARMSX2RAStateKeyTotalPoints: @(totalPoints),
        ARMSX2RAStateKeyGameId: @(gameId),
        ARMSX2RAStateKeyHasAchievements: @(hasAchievements),
        ARMSX2RAStateKeyHasLeaderboards: @(hasLeaderboards),
        ARMSX2RAStateKeyHasRichPresence: @(hasRichPresence),
    };
}

+ (nonnull NSArray<NSDictionary<ARMSX2RAStateKey, id> *> *)retroAchievementsForCurrentGame {
    std::vector<Achievements::AchievementInfo> achievements;
    if (!Achievements::GetCurrentAchievementList(&achievements))
        return @[];

    NSMutableArray<NSDictionary<ARMSX2RAStateKey, id> *> *result = [NSMutableArray arrayWithCapacity:achievements.size()];
    for (const Achievements::AchievementInfo& achievement : achievements) {
        [result addObject:@{
            ARMSX2RAStateKeyId: @(achievement.id),
            ARMSX2RAStateKeyTitle: ARMSX2NSStringFromStdString(achievement.title),
            ARMSX2RAStateKeyDescription: ARMSX2NSStringFromStdString(achievement.description),
            ARMSX2RAStateKeyBadgePath: ARMSX2NSStringFromStdString(achievement.badge_path),
            ARMSX2RAStateKeyMeasuredProgress: ARMSX2NSStringFromStdString(achievement.measured_progress),
            ARMSX2RAStateKeyPoints: @(achievement.points),
            ARMSX2RAStateKeyState: @(achievement.state),
            ARMSX2RAStateKeyCategory: @(achievement.category),
            ARMSX2RAStateKeyBucket: @(achievement.bucket),
            ARMSX2RAStateKeyMeasuredPercent: @(achievement.measured_percent),
            ARMSX2RAStateKeySubsetId: @(achievement.subset_id),
            ARMSX2RAStateKeyAchievementType: @(achievement.type),
            ARMSX2RAStateKeyUnlockTime: @(achievement.unlock_time),
            ARMSX2RAStateKeyRarity: @(achievement.rarity),
            ARMSX2RAStateKeyRarityHardcore: @(achievement.rarity_hardcore),
        }];
    }

    return result;
}

+ (nonnull NSArray<NSDictionary<ARMSX2RAStateKey, id> *> *)retroAchievementsSubsets {
    std::vector<Achievements::SubsetInfo> subsets;
    Achievements::GetCurrentSubsets(&subsets);
    NSMutableArray<NSDictionary<ARMSX2RAStateKey, id> *> *result = [NSMutableArray arrayWithCapacity:subsets.size()];
    for (const Achievements::SubsetInfo& subset : subsets) {
        [result addObject:@{
            ARMSX2RAStateKeyId: @(subset.id),
            ARMSX2RAStateKeyTitle: ARMSX2NSStringFromStdString(subset.title),
            ARMSX2RAStateKeyUnlockedAchievements: @(subset.unlocked_achievements),
            ARMSX2RAStateKeyTotalAchievements: @(subset.total_achievements),
            ARMSX2RAStateKeyUnlockedPoints: @(subset.unlocked_points),
            ARMSX2RAStateKeyTotalPoints: @(subset.total_points),
        }];
    }
    return result;
}

+ (nonnull NSArray<NSDictionary<ARMSX2RAStateKey, id> *> *)retroAchievementsLeaderboards {
    std::vector<Achievements::LeaderboardInfo> leaderboards;
    Achievements::GetCurrentLeaderboards(&leaderboards);
    NSMutableArray<NSDictionary<ARMSX2RAStateKey, id> *> *result = [NSMutableArray arrayWithCapacity:leaderboards.size()];
    for (const Achievements::LeaderboardInfo& lboard : leaderboards) {
        [result addObject:@{
            ARMSX2RAStateKeyId: @(lboard.id),
            ARMSX2RAStateKeyTitle: ARMSX2NSStringFromStdString(lboard.title),
            ARMSX2RAStateKeyDescription: ARMSX2NSStringFromStdString(lboard.description),
            ARMSX2RAStateKeySubsetId: @(lboard.subset_id),
            ARMSX2RAStateKeyLowerIsBetter: @(lboard.lower_is_better),
        }];
    }
    return result;
}

static dispatch_queue_t ARMSX2RALibraryQueue()
{
    static dispatch_queue_t queue = dispatch_queue_create("armsx2.retroachievements.library",
        dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    return queue;
}

static NSURL* ARMSX2RALibraryCacheURL(NSString* name)
{
    NSURL* dir = [[NSFileManager.defaultManager URLsForDirectory:NSCachesDirectory inDomains:NSUserDomainMask].firstObject
        URLByAppendingPathComponent:@"RetroAchievements" isDirectory:YES];
    [NSFileManager.defaultManager createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil];
    return [dir URLByAppendingPathComponent:name];
}

static NSString* ARMSX2RADiscHash(NSString* path)
{
    path = ARMSX2DiscsAtPath(path).firstObject ?: path;
    NSDictionary* attributes = [NSFileManager.defaultManager attributesOfItemAtPath:path error:nil];
    if (!attributes)
        return nil;
    NSString* key = [NSString stringWithFormat:@"%@|%llu|%.0f", path.lastPathComponent, attributes.fileSize,
        attributes.fileModificationDate.timeIntervalSince1970];
    NSURL* url = ARMSX2RALibraryCacheURL(@"disc-hashes.plist");
    NSMutableDictionary<NSString*, NSString*>* hashes = [NSMutableDictionary dictionaryWithContentsOfURL:url] ?: [NSMutableDictionary dictionary];
    if (NSString* cached = hashes[key])
        return cached;

    std::string hash;
    {
        // Hashing repoints the global CDVD: hold the disc read lock, as ARMSX2PopulateGameListEntryForISO does.
        const std::lock_guard<std::mutex> readLock(s_discReadMutex);
        if (s_vmThreadActive.load(std::memory_order_acquire) || s_requestVMBoot.load(std::memory_order_acquire))
            return nil;
        hash = Achievements::GetGameHashForImage(path.UTF8String);
    }
    if (hash.empty())
        return nil;
    hashes[key] = ARMSX2NSStringFromStdString(hash);
    [hashes writeToURL:url error:nil];
    return hashes[key];
}

static NSDictionary<NSString*, NSNumber*>* ARMSX2RAHashLibrary()
{
    static NSDictionary* cache;
    NSURL* url = ARMSX2RALibraryCacheURL(@"hash-library.plist");
    if (!cache)
        cache = [NSDictionary dictionaryWithContentsOfURL:url];
    NSDate* fetched = cache[@"fetched"];
    if (fetched && -fetched.timeIntervalSinceNow < 24 * 60 * 60)
        return cache[@"ids"];

    std::unordered_map<std::string, u32> ids;
    if (!Achievements::FetchHashLibrary(&ids))
        return cache[@"ids"];
    NSMutableDictionary<NSString*, NSNumber*>* table = [NSMutableDictionary dictionaryWithCapacity:ids.size()];
    for (const auto& [hash, game_id] : ids)
        table[ARMSX2NSStringFromStdString(hash).lowercaseString] = @(game_id);
    cache = @{ @"fetched": NSDate.date, @"ids": table };
    [cache writeToURL:url error:nil];
    return table;
}

static NSDictionary<NSNumber*, NSArray<NSNumber*>*>* ARMSX2RAUserProgress()
{
    static NSDictionary<NSNumber*, NSArray<NSNumber*>*>* progress;
    static NSDate* fetched;
    static std::string user;
    const std::string current_user = Host::GetBaseStringSettingValue("Achievements", "Username");
    if (progress && user == current_user && -fetched.timeIntervalSinceNow < 10 * 60)
        return progress;

    std::unordered_map<u32, Achievements::UserProgress> entries;
    if (!Achievements::FetchAllUserProgress(&entries))
        return nil;
    NSMutableDictionary* table = [NSMutableDictionary dictionaryWithCapacity:entries.size()];
    for (const auto& [game_id, entry] : entries)
        table[@(game_id)] = @[@(entry.total), @(entry.unlocked), @(entry.unlocked_hardcore)];
    progress = table;
    fetched = NSDate.date;
    user = current_user;
    return progress;
}

+ (void)fetchRetroAchievementsProgressForImage:(NSString*)path completion:(void (^)(NSDictionary<ARMSX2RAStateKey, id>* _Nullable))completion {
    void (^callback)(NSDictionary<ARMSX2RAStateKey, id>* _Nullable) = [completion copy];
    dispatch_async(ARMSX2RALibraryQueue(), ^{
        NSDictionary<ARMSX2RAStateKey, id>* result = nil;
        NSString* hash = ARMSX2RADiscHash(path);
        NSDictionary<NSString*, NSNumber*>* ids = hash ? ARMSX2RAHashLibrary() : nil;
        if (ids) {
            NSNumber* gameId = ids[hash] ?: @0;
            NSDictionary<NSNumber*, NSArray<NSNumber*>*>* progress = gameId.unsignedIntValue ? ARMSX2RAUserProgress() : nil;
            if (NSArray<NSNumber*>* counts = progress[gameId]) {
                result = @{ ARMSX2RAStateKeyGameId: gameId, ARMSX2RAStateKeyTotalAchievements: counts[0],
                    ARMSX2RAStateKeyUnlockedAchievements: counts[1], ARMSX2RAStateKeyUnlockedHardcore: counts[2] };
            } else if (progress) {
                result = @{ ARMSX2RAStateKeyGameId: gameId, ARMSX2RAStateKeyUnlockedAchievements: @0 };
            } else {
                result = @{ ARMSX2RAStateKeyGameId: gameId };
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{ callback(result); });
    });
}

+ (void)fetchRetroAchievementsSetsForImage:(NSString*)path completion:(void (^)(NSString* _Nonnull))completion {
    void (^callback)(NSString* _Nonnull) = [completion copy];
    dispatch_async(ARMSX2RALibraryQueue(), ^{
        NSString* hash = ARMSX2RADiscHash(path);
        NSString* json = hash ? ARMSX2NSStringFromStdString(Achievements::GetGameSetsJSONForHash(hash.UTF8String)) : @"";
        dispatch_async(dispatch_get_main_queue(), ^{ callback(json); });
    });
}

+ (void)fetchRetroAchievementsLeaderboard:(NSInteger)leaderboardId first:(NSInteger)first count:(NSInteger)count completion:(nonnull ARMSX2RetroAchievementsLeaderboardCompletion)completion {
    ARMSX2RetroAchievementsLeaderboardCompletion callback = [completion copy];
    // Its own queue: the request blocks for as long as the server takes, and login must not wait behind it.
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        std::vector<Achievements::LeaderboardEntry> entries;
        u32 total = 0;
        Error error;
        const bool ok = Achievements::FetchLeaderboardEntries(static_cast<u32>(leaderboardId), static_cast<u32>(first),
            static_cast<u32>(count), &entries, &total, &error);
        NSMutableArray<NSDictionary<ARMSX2RAStateKey, id> *> *result = [NSMutableArray arrayWithCapacity:entries.size()];
        for (const Achievements::LeaderboardEntry& entry : entries) {
            [result addObject:@{
                ARMSX2RAStateKeyUser: ARMSX2NSStringFromStdString(entry.user),
                ARMSX2RAStateKeyScore: ARMSX2NSStringFromStdString(entry.score),
                ARMSX2RAStateKeyRank: @(entry.rank),
                ARMSX2RAStateKeySubmitted: @(entry.submitted),
                ARMSX2RAStateKeyIsSelf: @(entry.is_self),
            }];
        }
        NSString* message = ok ? nil : ARMSX2NSStringFromStdString(error.GetDescription());
        dispatch_async(dispatch_get_main_queue(), ^{ callback(result, total, message); });
    });
}

+ (nonnull NSDictionary<ARMSX2RAStateKey, id> *)retroAchievementsIndicators {
    Achievements::OverlayIndicators indicators;
    Achievements::GetOverlayIndicators(&indicators);
    return @{
        ARMSX2RAStateKeyChallenges: ARMSX2IndicatorArray(indicators.challenges),
        ARMSX2RAStateKeyProgress: ARMSX2IndicatorArray(indicators.progress),
        ARMSX2RAStateKeyTrackers: ARMSX2IndicatorArray(indicators.trackers),
        ARMSX2RAStateKeyOverlayPosition: @(static_cast<int>(EmuConfig.Achievements.OverlayPosition)),
    };
}

+ (nullable ARMSX2RetroAchievementsToastInfo *)consumePendingRetroAchievementsNotification {
    __block ARMSX2RetroAchievementsToastInfo* pending = nil;
    void (^consume)(void) = ^{
        pending = s_pendingRetroAchievementsNotification;
        s_pendingRetroAchievementsNotification = nil;
    };

    if ([NSThread isMainThread]) {
        consume();
    } else {
        dispatch_sync(dispatch_get_main_queue(), consume);
    }

    return pending;
}

+ (BOOL)isRetroAchievementsHardcoreActive {
    return ARMSX2RetroAchievementsHardcoreActive() ? YES : NO;
}

+ (void)setRetroAchievementsEnabled:(BOOL)enabled {
    const bool enable = enabled ? true : false;
    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        if (EmuConfig.Achievements.Enabled == enable) {
            ARMSX2SaveBaseSettingBool("Achievements", "Enabled", enable);
            if (!enable || !ARMSX2RetroAchievementsHardcoreAvailable)
                ARMSX2SaveBaseSettingBool("Achievements", "ChallengeMode", false);
            ARMSX2_PostRetroAchievementsStateChanged();
            return;
        }

        ARMSX2UpdateAchievementsSettings(^{
            EmuConfig.Achievements.Enabled = enable;
            if (!enable || !ARMSX2RetroAchievementsHardcoreAvailable)
                EmuConfig.Achievements.HardcoreMode = false;
            ARMSX2SaveBaseSettingBool("Achievements", "Enabled", enable);
            if (!enable || !ARMSX2RetroAchievementsHardcoreAvailable)
                ARMSX2SaveBaseSettingBool("Achievements", "ChallengeMode", false);
        });
        NSLog(@"[ARMSX2Bridge] RetroAchievements enabled=%d", enable ? 1 : 0);
    });
}

+ (void)setRetroAchievementsHardcore:(BOOL)enabled {
    const bool enable = enabled ? true : false;
    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        if (!ARMSX2RetroAchievementsHardcoreAvailable) {
            ARMSX2ForceRetroAchievementsHardcoreOff();
            ARMSX2_PostRetroAchievementsStateChanged();
            if (enable)
                NSLog(@"[ARMSX2Bridge] RetroAchievements hardcore rejected: unavailable");
            return;
        }

        if (EmuConfig.Achievements.HardcoreMode == enable) {
            ARMSX2SaveBaseSettingBool("Achievements", "ChallengeMode", enable);
            ARMSX2_PostRetroAchievementsStateChanged();
            return;
        }

        ARMSX2UpdateAchievementsSettings(^{
            EmuConfig.Achievements.HardcoreMode = enable;
            ARMSX2SaveBaseSettingBool("Achievements", "ChallengeMode", enable);
        });
        NSLog(@"[ARMSX2Bridge] RetroAchievements hardcore=%d", enable ? 1 : 0);
    });
}

+ (void)setRetroAchievementsNotifications:(BOOL)enabled {
    const bool enable = enabled ? true : false;
    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        ARMSX2UpdateAchievementsSettings(^{
            EmuConfig.Achievements.Notifications = enable;
            ARMSX2SaveBaseSettingBool("Achievements", "Notifications", enable);
        });
    });
}

+ (void)setRetroAchievementsLeaderboards:(BOOL)enabled {
    const bool enable = enabled ? true : false;
    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        ARMSX2UpdateAchievementsSettings(^{
            EmuConfig.Achievements.LeaderboardNotifications = enable;
            ARMSX2SaveBaseSettingBool("Achievements", "LeaderboardNotifications", enable);
        });
    });
}

+ (void)setRetroAchievementsOverlays:(BOOL)enabled {
    const bool enable = enabled ? true : false;
    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        ARMSX2UpdateAchievementsSettings(^{
            EmuConfig.Achievements.Overlays = enable;
            ARMSX2SaveBaseSettingBool("Achievements", "Overlays", enable);
        });
    });
}

+ (void)setRetroAchievementsSetting:(nonnull NSString *)key enabled:(BOOL)enabled {
    const std::string name(key.UTF8String ?: "");
    const bool enable = enabled ? true : false;
    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        ARMSX2UpdateAchievementsSettings(^{
            Pcsx2Config::AchievementsOptions& options = EmuConfig.Achievements;
            if (name == "LBOverlays")
                options.LBOverlays = enable;
            else if (name == "SoundEffects")
                options.SoundEffects = enable;
            else if (name == "BonusSets")
                options.BonusSets = enable;
            else if (name == "EncoreMode")
                options.EncoreMode = enable;
            else if (name == "SpectatorMode")
                options.SpectatorMode = enable;
            else if (name == "UnofficialTestMode")
                options.UnofficialTestMode = enable;
            else
                return;
            ARMSX2SaveBaseSettingBool("Achievements", name.c_str(), enable);
        });
    });
}

+ (void)setRetroAchievementsOverlayPosition:(int)position {
    const int value = std::clamp(position, 0, static_cast<int>(AchievementOverlayPosition::MaxCount) - 1);
    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        ARMSX2UpdateAchievementsSettings(^{
            EmuConfig.Achievements.OverlayPosition = static_cast<AchievementOverlayPosition>(value);
            if (!ARMSX2HasBaseSettings())
                return;
            Host::SetBaseIntSettingValue("Achievements", "OverlayPosition", value);
            Host::CommitBaseSettingChanges();
        });
    });
}

+ (void)setRetroAchievementsDuration:(nonnull NSString *)key seconds:(int)seconds {
    const std::string name(key.UTF8String ?: "");
    const u32 value = static_cast<u32>(std::clamp(seconds,
        static_cast<int>(Pcsx2Config::AchievementsOptions::MINIMUM_NOTIFICATION_DURATION),
        static_cast<int>(Pcsx2Config::AchievementsOptions::MAXIMUM_NOTIFICATION_DURATION)));
    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        ARMSX2UpdateAchievementsSettings(^{
            Pcsx2Config::AchievementsOptions& options = EmuConfig.Achievements;
            if (name == "NotificationsDuration")
                options.NotificationsDuration = value;
            else if (name == "LeaderboardsDuration")
                options.LeaderboardsDuration = value;
            else
                return;
            if (!ARMSX2HasBaseSettings())
                return;
            Host::SetBaseIntSettingValue("Achievements", name.c_str(), static_cast<int>(value));
            Host::CommitBaseSettingChanges();
        });
    });
}

+ (void)loginRetroAchievementsWithUsername:(nonnull NSString *)username password:(nonnull NSString *)password completion:(nullable ARMSX2RetroAchievementsCompletion)completion {
    NSString* trimmedUsername = [username stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    NSString* nativePassword = password ?: @"";
    ARMSX2RetroAchievementsCompletion callback = [completion copy];

    if (trimmedUsername.length == 0 || nativePassword.length == 0) {
        if (callback)
            dispatch_async(dispatch_get_main_queue(), ^{ callback(NO, @"Enter your RetroAchievements username and password."); });
        return;
    }

    std::string user(trimmedUsername.UTF8String ?: "");
    std::string pass(nativePassword.UTF8String ?: "");

    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        @autoreleasepool {
            if (!EmuConfig.Achievements.Enabled) {
                Pcsx2Config::AchievementsOptions old_config = EmuConfig.Achievements;
                EmuConfig.Achievements.Enabled = true;
                ARMSX2SaveBaseSettingBool("Achievements", "Enabled", true);
                Achievements::UpdateSettings(old_config);
            }

            if (!ARMSX2EnsureAchievementsClientInitialized()) {
                NSString* message = @"RetroAchievements could not initialize its network client.";
                NSLog(@"[ARMSX2Bridge] RetroAchievements login result=0 message=%@", message);
                ARMSX2_PostRetroAchievementsStateChanged();
                if (callback)
                    dispatch_async(dispatch_get_main_queue(), ^{ callback(NO, message); });
                return;
            }

            Error error;
            const bool result = Achievements::Login(user.c_str(), pass.c_str(), &error);
            NSString* message = result ? @"RetroAchievements login successful." :
                (error.IsValid() ? ARMSX2NSStringFromStdString(error.GetDescription()) : @"RetroAchievements login failed.");

            if (result && ARMSX2HasBaseSettings())
                Host::CommitBaseSettingChanges();

            NSLog(@"[ARMSX2Bridge] RetroAchievements login result=%d message=%@", result ? 1 : 0, message);
            ARMSX2_PostRetroAchievementsStateChanged();

            if (callback)
                dispatch_async(dispatch_get_main_queue(), ^{ callback(result ? YES : NO, message); });

            // The client now logs in with its new token. A game polls it only while it runs, so with none or a paused
            // one nothing else would take the answer.
            if (result)
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ Achievements::FlushPendingRequests(20.0f); });
        }
    });
}

+ (void)logoutRetroAchievements {
    dispatch_async(ARMSX2RetroAchievementsQueue(), ^{
        Achievements::Logout();
        if (ARMSX2HasBaseSettings())
            Host::CommitBaseSettingChanges();
        NSLog(@"[ARMSX2Bridge] RetroAchievements logout");
        ARMSX2_PostRetroAchievementsStateChanged();
    });
}

@end
