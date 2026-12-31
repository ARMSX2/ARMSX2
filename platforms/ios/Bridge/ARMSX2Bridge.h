// ARMSX2Bridge.h — ObjC bridge for C++ emulator control
// SPDX-License-Identifier: GPL-3.0+

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#import "ARMSX2BridgeKeys.h"

/// Input held for a random time between the two. Bit n is ARMSX2PadButton n, up to R3.
typedef struct {
    uint32_t buttons;
    /// X and Y of the left stick, then the right one, a byte each. 0x7f7f7f7f leaves both to the player.
    uint32_t sticks;
    double minMS;
    double maxMS;
} ARMSX2PadMacroPhase;

typedef NS_ENUM(NSInteger, ARMSX2PadButton) {
    ARMSX2PadButtonUp = 0,
    ARMSX2PadButtonDown,
    ARMSX2PadButtonLeft,
    ARMSX2PadButtonRight,
    ARMSX2PadButtonCross,
    ARMSX2PadButtonCircle,
    ARMSX2PadButtonSquare,
    ARMSX2PadButtonTriangle,
    ARMSX2PadButtonL1,
    ARMSX2PadButtonR1,
    ARMSX2PadButtonL2,
    ARMSX2PadButtonR2,
    ARMSX2PadButtonStart,
    ARMSX2PadButtonSelect,
    ARMSX2PadButtonL3,
    ARMSX2PadButtonR3,
    ARMSX2PadButtonPressure,
};

@interface ARMSX2SaveStateSlotInfo : NSObject
@property (nonatomic, assign) NSInteger slot;
@property (nonatomic, assign) BOOL occupied;
@property (nonatomic, copy, nonnull) NSString *filePath;
@property (nonatomic, copy, nonnull) NSString *fileName;
@property (nonatomic, strong, nullable) NSDate *modifiedDate;
@property (nonatomic, strong, nullable) NSData *previewPNGData;
@end

@interface ARMSX2MemoryCardBackup : NSObject
@property (nonatomic, copy, nonnull) NSString *path;
@property (nonatomic, strong, nonnull) NSDate *takenAt;
/// Of the card's contents, not of the kept file.
@property (nonatomic, assign) unsigned long long sizeBytes;
/// The space the kept file takes.
@property (nonatomic, assign) int64_t byteCount;
/// NO for a damaged card that was kept before a restore.
@property (nonatomic, assign, getter=isHealthy) BOOL healthy;
@property (nonatomic, assign) BOOL beforeRestore;
/// The serial of the game that was starting, or empty.
@property (nonatomic, copy, nonnull) NSString *game;
@end

/// Reads a game's disc image in any form the core can (ISO, CHD, CSO, ZSO, GZ), apart from the running game's.
@interface ARMSX2DiscReader : NSObject
- (nullable instancetype)initWithPath:(nonnull NSString *)path;
- (nonnull instancetype)init NS_UNAVAILABLE;
/// The 2048 data bytes of each of `count` sectors from `sector`; shorter where the disc ends or can't be read.
- (nonnull NSData *)readSectors:(NSInteger)count from:(NSInteger)sector NS_SWIFT_NAME(read(sectors:from:));
@end

/// Unpacks a small zstd file held whole in memory.
@interface ARMSX2Zstd : NSObject
/// Nil when it is damaged, does not say its size, or unpacks to more than `limit` bytes.
+ (nullable NSData *)decompress:(nonnull NSData *)data limit:(NSInteger)limit NS_SWIFT_NAME(decompress(_:limit:));
@end

@interface ARMSX2BIOSInfo : NSObject
@property (nonatomic, copy, nonnull) NSString *fileName;
@property (nonatomic, copy, nonnull) NSString *filePath;
@property (nonatomic, copy, nonnull) NSString *regionName;
@property (nonatomic, copy, nonnull) NSString *countryCode;
@property (nonatomic, copy, nonnull) NSString *descriptionText;
@property (nonatomic, assign) BOOL valid;
@end

@interface ARMSX2RetroAchievementsToastInfo : NSObject
@property (nonatomic, copy, nonnull) NSString *title;
@property (nonatomic, copy, nonnull) NSString *message;
@property (nonatomic, copy, nonnull) NSString *badgePath;
@property (nonatomic, assign) NSTimeInterval duration;
@end

@interface ARMSX2SavesResult : NSObject
/// What went wrong. Nil after a cancel, too.
@property (nonatomic, copy, nullable) NSString *problem;
@property (nonatomic, assign) NSInteger cards;
@property (nonatomic, assign) NSInteger states;
/// Empty or damaged, so left out.
@property (nonatomic, assign) NSInteger damaged;
/// Could not be written, though there is space.
@property (nonatomic, assign) NSInteger failed;
/// Save states left out because their game has no free slot.
@property (nonatomic, assign) NSInteger withoutSlot;
@end

typedef void (^ARMSX2SaveStateCompletion)(BOOL success);
typedef void (^ARMSX2TemporaryStateCreationCompletion)(NSString * _Nullable token);
typedef void (^ARMSX2RetroAchievementsCompletion)(BOOL success, NSString * _Nonnull message);
typedef void (^ARMSX2RetroAchievementsLeaderboardCompletion)(NSArray<NSDictionary<ARMSX2RAStateKey, id> *> * _Nonnull entries, NSInteger totalEntries, NSString * _Nullable error);

@interface ARMSX2Bridge : NSObject

// ISO management
+ (nullable NSString *)currentISOPath;
+ (nullable NSString *)currentGameISOName;
+ (nullable NSString *)discInDriveName;
+ (nonnull NSString *)libraryNameForPath:(nonnull NSString *)path NS_SWIFT_NAME(libraryName(forPath:));
+ (nonnull NSArray<NSString *> *)discNamesForGame:(nonnull NSString *)isoName NS_SWIFT_NAME(discNames(forGame:));
+ (nonnull NSString *)isoDirectory;
+ (nonnull NSString *)documentsDirectory;
+ (nonnull NSArray<NSDictionary<ARMSX2GameLibraryKey, id> *> *)availableISOEntries;
// True for a file the library lists, so an import can't report one that never appears.
+ (BOOL)isGameImageAtPath:(nonnull NSString *)path NS_SWIFT_NAME(isGameImage(atPath:));
+ (nonnull NSDictionary<ARMSX2GameLibraryKey, NSString *> *)gameMetadataForISO:(nonnull NSString *)isoName;
+ (nullable NSString *)englishTitleForSerial:(nonnull NSString *)serial NS_SWIFT_NAME(englishTitle(forSerial:));
+ (nullable NSString *)linkedDiscPathForELF:(nonnull NSString *)elfName NS_SWIFT_NAME(linkedDiscPath(forELF:));
+ (void)setLinkedDiscPath:(nullable NSString *)discPath forELF:(nonnull NSString *)elfName NS_SWIFT_NAME(setLinkedDiscPath(_:forELF:));
/// These two return NO when the game could not be recognized.
+ (BOOL)clearCacheForISO:(nonnull NSString *)isoName NS_SWIFT_NAME(clearCache(forISO:));
+ (BOOL)deleteGameDataForISO:(nonnull NSString *)isoName NS_SWIFT_NAME(deleteGameData(forISO:));
+ (BOOL)deleteISO:(nonnull NSString *)isoName deleteGameData:(BOOL)deleteGameData NS_SWIFT_NAME(deleteISO(_:deleteGameData:));
+ (void)changeDiscToISO:(nonnull NSString *)isoName completion:(nullable ARMSX2SaveStateCompletion)completion NS_SWIFT_NAME(changeDisc(toISO:completion:));
+ (void)ejectDiscWithCompletion:(nullable ARMSX2SaveStateCompletion)completion NS_SWIFT_NAME(ejectDisc(completion:));

// ISO boot
+ (BOOL)canResolveISO:(nonnull NSString *)isoName NS_SWIFT_NAME(canResolveISO(_:));
/// The game is a playlist, or the disc itself.
+ (void)bootISO:(nonnull NSString *)isoName ofGame:(nonnull NSString *)game NS_SWIFT_NAME(bootISO(_:ofGame:));

// Favorites
+ (BOOL)isFavorite:(nonnull NSString *)isoName;
+ (void)setFavorite:(nonnull NSString *)isoName favorite:(BOOL)favorite;

@end

@interface ARMSX2Bridge (Input)

// Pad input
+ (void)setPadButton:(ARMSX2PadButton)button pressed:(BOOL)pressed;
/// `key` is a USB HID usage. NO for a key the game has no use for.
+ (BOOL)setKeyboardKey:(NSInteger)key down:(BOOL)down;
+ (void)releaseKeyboardKeys;
/// Plays the phases on the first pad in game time, 0 `repeats` until stopped. One started in a paused game waits for it.
/// Pausing stops it, and Hardcore refuses it.
+ (BOOL)startPadMacro:(nonnull NSString *)name phases:(nonnull const ARMSX2PadMacroPhase *)phases
                count:(NSUInteger)count repeats:(NSUInteger)repeats NS_SWIFT_NAME(startPadMacro(_:phases:count:repeats:));
+ (void)stopPadMacro:(nonnull NSString *)name NS_SWIFT_NAME(stopPadMacro(_:));
/// Milliseconds since it started, negative when it doesn't play.
+ (double)padMacroTime:(nonnull NSString *)name NS_SWIFT_NAME(padMacroTime(_:));
/// Records the first pad while the game runs, whatever holds the buttons.
+ (void)startPadRecordingWithLimit:(double)milliseconds steps:(NSUInteger)steps NS_SWIFT_NAME(startPadRecording(limit:steps:));
/// Milliseconds recorded so far, negative when it doesn't record or is full.
+ (double)padRecordingTime;
/// The recording as an array of ARMSX2PadMacroPhase.
+ (nonnull NSData *)stopPadRecording;
+ (void)setLeftStickX:(float)x Y:(float)y;
+ (void)setRightStickX:(float)x Y:(float)y;
+ (void)configureControllerMacroInputMask:(uint32_t)inputMask
                             modifierMask:(uint32_t)modifierMask
    NS_SWIFT_NAME(configureControllerMacroInput(mask:modifierMask:));
+ (void)consumeControllerMacroInputMask:(uint32_t)inputMask
    NS_SWIFT_NAME(consumeControllerMacroInput(mask:));

// Device haptic fallback for game rumble when no rumble-capable controller is connected.
+ (void)triggerDeviceHapticLarge:(NSUInteger)large small:(NSUInteger)small;
+ (void)testControllerRumble;
+ (void)setRuntimeHapticFeedback:(BOOL)enabled;

// Gamepad button mapping
+ (nonnull NSArray<NSString *> *)connectedGamepads;  // each kind once, the one used last first
+ (void)startButtonCaptureForController:(nonnull NSString *)controller NS_SWIFT_NAME(startButtonCapture(for:));
+ (void)stopButtonCapture;
+ (void)pollGamepadForCapture;  // call from main thread when VM is not running
+ (int)capturedButton;  // returns SDL_GamepadButton, GAMEPAD_LEFT_TRIGGER, GAMEPAD_RIGHT_TRIGGER or -1
+ (void)setButtonMapping:(int)ps2Index toSDLButton:(int)sdlButton forController:(nonnull NSString *)controller NS_SWIFT_NAME(setButtonMapping(_:toSDLButton:for:));
+ (int)getButtonMapping:(int)ps2Index forController:(nonnull NSString *)controller NS_SWIFT_NAME(getButtonMapping(_:for:));
+ (void)resetButtonMappingForController:(nonnull NSString *)controller NS_SWIFT_NAME(resetButtonMapping(for:));
+ (void)resetButtonMappings;

@end

@interface ARMSX2Bridge (LivePreview)

// Silent, private save-state transaction used by the in-game Per-Game Settings
// live preview. These states never occupy a user slot and never emit an OSD.
+ (void)beginPerGameLivePreviewWithCompletion:(nullable ARMSX2TemporaryStateCreationCompletion)completion NS_SWIFT_NAME(beginPerGameLivePreview(completion:));
+ (void)refreshPerGameLivePreviewBaselineForToken:(nonnull NSString *)token afterSave:(BOOL)afterSave NS_SWIFT_NAME(refreshPerGameLivePreviewBaseline(token:afterSave:));
+ (void)applyPerGameLivePreviewForToken:(nonnull NSString *)token completion:(nullable ARMSX2SaveStateCompletion)completion NS_SWIFT_NAME(applyPerGameLivePreview(token:completion:));
+ (void)restorePerGameLivePreviewStateForToken:(nonnull NSString *)token completion:(nullable ARMSX2SaveStateCompletion)completion NS_SWIFT_NAME(restorePerGameLivePreviewState(token:completion:));
+ (void)finishPerGameLivePreviewForToken:(nonnull NSString *)token completion:(nullable ARMSX2SaveStateCompletion)completion NS_SWIFT_NAME(finishPerGameLivePreview(token:completion:));

@end

@interface ARMSX2Bridge (Skins)

+ (nonnull NSArray<NSURL *> *)extractControllerSkinArchiveAtURL:(nonnull NSURL *)archiveURL
                                                    toDirectory:(nonnull NSURL *)destinationDirectory
    NS_SWIFT_NAME(extractControllerSkinArchive(at:to:));

+ (nullable NSData *)peekSkinManifestDataAtURL:(nonnull NSURL *)archiveURL
    NS_SWIFT_NAME(peekSkinManifestData(at:));

+ (nonnull NSArray<NSURL *> *)extractSkinPackageArchiveAtURL:(nonnull NSURL *)archiveURL
                                                    toDirectory:(nonnull NSURL *)destinationDirectory
    NS_SWIFT_NAME(extractSkinPackageArchive(at:to:));

@end

@interface ARMSX2Bridge (Audio)

// Extracts one MP3 or WAV for each required UI-audio role. Archive folders are
// ignored and the validated files are flattened into the destination.
+ (nonnull NSArray<NSURL *> *)extractAudioPackArchiveAtURL:(nonnull NSURL *)archiveURL
                                               toDirectory:(nonnull NSURL *)destinationDirectory
                                                     error:(NSError * _Nullable * _Nullable)error
    NS_SWIFT_NAME(extractAudioPackArchive(at:to:error:));

// Audio
+ (int)emulatorVolumePercent;
+ (void)setEmulatorVolumePercent:(int)value;
+ (void)setPerGameLivePreviewAudioMuted:(BOOL)muted;

@end

@interface ARMSX2Bridge (VM)

// Game render view (for UIViewRepresentable)
+ (nonnull UIView *)gameRenderView;
+ (void)prepareGameRenderViewForCurrentRenderer;

// VM control
+ (void)requestVMStop;
+ (void)setVMPaused:(BOOL)paused;
+ (void)setFullScreen:(BOOL)enabled;
+ (BOOL)isSDLFullscreen;
+ (void)setOverlayTexts:(nullable NSBundle *)texts;

// Info
+ (nonnull NSString *)buildVersion;
+ (BOOL)isJITAvailable;
+ (BOOL)isNoJITFallbackActive;
/// For code that both builds share. A text or call that must not be in the App Store app needs `#if !ARMSX2_APP_STORE`.
+ (BOOL)isAppStoreBuild;
+ (BOOL)isIdleVMPrewarmResolved;

// OSD overlay
+ (void)setPerformanceOverlayVisible:(BOOL)visible;
+ (void)applyOsdPreset:(int)preset;  // 0=off, 1=simple, 2=detail, 3=full

// Permanently releases the selected optional runtime resources for the current VM session.
+ (void)releaseNonEmulationResources:(NSUInteger)releaseFlags;
+ (BOOL)isEmulationOnlyModeActive;

// Accessibility: structured device stats for the VoiceOver HUD mirror.
+ (nonnull NSDictionary<NSString *, id> *)deviceStatsForAccessibility;

// A thread-safe copy of PerformanceMetrics' 150-sample frame-time ring and its write
// cursor, for the adaptive-resolution controller.
+ (nonnull NSData *)frameTimeHistory;
+ (NSUInteger)frameTimeHistoryPos;

// Runtime speed control
+ (int)limiterMode;
+ (void)setRuntimeFastForwardEnabled:(BOOL)enabled speedPercent:(int)percent
    NS_SWIFT_NAME(setRuntimeFastForward(enabled:speedPercent:));
+ (int)runtimeFastForwardPercent;
+ (void)setRuntimeEmulationSpeedPercent:(int)percent
    NS_SWIFT_NAME(setRuntimeEmulationSpeedPercent(_:));
+ (void)setPresentFPSCap:(float)fps NS_SWIFT_NAME(setPresentFPSCap(_:));
// Frame skip and side-by-side VR, read from the settings and applied to the GS.
+ (void)applyPresentationOptions;
// True once the game's own program runs, after the BIOS intro.
+ (BOOL)isGameExecutableRunning;
// True once a save state has loaded since the game booted, the automatic one included.
+ (BOOL)saveStateLoadedSinceBoot;

// VM lifecycle for menu flow
+ (BOOL)isVMRunning;
+ (BOOL)isVMPaused;
+ (BOOL)hasBIOS;
+ (void)requestVMBoot;
+ (void)requestVMBootLoadingLastSaveState:(BOOL)loadLastSaveState NS_SWIFT_NAME(requestVMBoot(loadLastSaveState:));
/// With `saveStatePath`, the game starts from that state instead, if it is one of its own.
+ (void)requestVMBootLoadingLastSaveState:(BOOL)loadLastSaveState saveStatePath:(nullable NSString *)saveStatePath
    NS_SWIFT_NAME(requestVMBoot(loadLastSaveState:saveStatePath:));

// DEV9 / Network
+ (nonnull NSArray<NSString *> *)dev9NetworkAdapters;

@end

@interface ARMSX2Bridge (GameSettings)

+ (nonnull NSDictionary<ARMSX2PerGameKey, id> *)gameSettingsForISO:(nullable NSString *)isoName NS_SWIFT_NAME(gameSettings(forISO:));
+ (nonnull NSDictionary<ARMSX2PerGameKey, id> *)gameSettingsForSerial:(nullable NSString *)serial
                                                                  crc:(nullable NSString *)crc NS_SWIFT_NAME(gameSettings(forSerial:crc:));
+ (nullable NSDictionary<ARMSX2PerGameKey, id> *)gameSettingsForCurrentGame;

@end

@interface ARMSX2Bridge (GameSettingsSave)

// Keys are "section\nkey", the same as in the perGameINI snapshot. NSNull deletes the key.
// Every other key in the file stays. NO when nothing was saved.
+ (BOOL)applyPerGameChanges:(nonnull NSDictionary<NSString *, id> *)changes forISO:(nullable NSString *)isoName NS_SWIFT_NAME(applyPerGameChanges(_:forISO:));
+ (BOOL)resetGameSettingsForISO:(nullable NSString *)isoName NS_SWIFT_NAME(resetGameSettings(forISO:));
// Reads only the settings file, so the library scan can call it off the main thread.
+ (BOOL)hasOwnSettingsForSerial:(nullable NSString *)serial crc:(nullable NSString *)crc NS_SWIFT_NAME(hasOwnSettings(forSerial:crc:));

@end

@interface ARMSX2Bridge (BIOS)

// BIOS management
+ (nonnull NSString *)biosDirectory;
+ (BOOL)isBIOSAtPath:(nonnull NSString *)path NS_SWIFT_NAME(isBIOS(atPath:));
+ (nonnull NSArray<ARMSX2BIOSInfo *> *)availableBIOSInfos;
+ (nonnull NSString *)defaultBIOSName;
+ (void)setDefaultBIOS:(nonnull NSString *)biosName;

@end

@interface ARMSX2Bridge (Settings)

// INI generic getter/setter
+ (int)getINIInt:(nonnull NSString *)section key:(nonnull NSString *)key defaultValue:(int)def;
+ (BOOL)getINIBool:(nonnull NSString *)section key:(nonnull NSString *)key defaultValue:(BOOL)def;
+ (float)getINIFloat:(nonnull NSString *)section key:(nonnull NSString *)key defaultValue:(float)def;
+ (nonnull NSString *)getINIString:(nonnull NSString *)section key:(nonnull NSString *)key defaultValue:(nonnull NSString *)def;
+ (void)setINIInt:(nonnull NSString *)section key:(nonnull NSString *)key value:(int)value;
+ (void)setINIBool:(nonnull NSString *)section key:(nonnull NSString *)key value:(BOOL)value;
+ (void)setINIFloat:(nonnull NSString *)section key:(nonnull NSString *)key value:(float)value;
+ (void)setINIString:(nonnull NSString *)section key:(nonnull NSString *)key value:(nonnull NSString *)value;
+ (void)clearINISection:(nonnull NSString *)section;
+ (void)applyGraphicsSettingsNow;
+ (void)flushINISettings;

// What the running game is actually using for each upscaling hack, keyed by INI key.
// Each entry has "effective", "reason" (ARMSX2GraphicsHackReason) and "pinned". The
// masks and the GameDB sit between the INI and the renderer, so this is the only way
// the settings screen can tell whether a toggle did anything. Refreshed on the
// ARMSX2GraphicsHackStateChanged notification.
+ (nonnull NSDictionary<NSString *, id> *)graphicsHackState;
+ (void)setGraphicsHackPinned:(nonnull NSString *)iniKey pinned:(BOOL)pinned NS_SWIFT_NAME(setGraphicsHackPinned(_:pinned:));

@end

@interface ARMSX2Bridge (Shaders)

// Preserves the archive tree, so each .slangp still resolves its stages by relative path.
// Empty with `error` set on failure; count the returned .slangp URLs to tell a real pack.
+ (nonnull NSArray<NSURL *> *)extractShaderPackArchiveAtURL:(nonnull NSURL *)archiveURL
                                                toDirectory:(nonnull NSURL *)destinationDirectory
                                                      error:(NSError * _Nullable * _Nullable)error
    NS_SWIFT_NAME(extractShaderPackArchive(at:to:error:));

// YES only on iOS 16+ with a GPU that supports the MetalFX spatial scaler; NO on the simulator.
+ (BOOL)isMetalFXSupported;

// A .slangp preset's parameters as a JSON array of {name, description, initial, minimum,
// maximum, step} in declaration order, or "[]" for none. nil when this build has no
// librashader or the preset won't load, with librashader's message in error. Reads files,
// so call it off the main thread.
+ (nullable NSString *)shaderPresetParametersAtPath:(nonnull NSString *)path error:(NSError * _Nullable * _Nullable)error NS_SWIFT_NAME(shaderPresetParameters(atPath:));

// Queues parameter values for the chain built from preset; the GS thread applies them before its next frame.
+ (void)setShaderChainParameters:(nonnull NSDictionary<NSString *, NSNumber *> *)params forPreset:(nonnull NSString *)preset NS_SWIFT_NAME(setShaderChainParameters(_:forPreset:));

// Lets the renderer load a preset that failed before once more, on its next frame.
+ (void)retryShaderChain;

// librashader's message when the last chain built for path failed, or nil.
+ (nullable NSError *)shaderChainErrorForPreset:(nonnull NSString *)path NS_SWIFT_NAME(shaderChainError(forPreset:));

@end

@interface ARMSX2Bridge (PerGameINI)

// Per-game INI access — reads/writes the per-game INI file
// (EmuFolders::GameSettings/<serial>_<crc>.ini) used by the game-settings and
// patch-enable-list helpers. Pass nil for isoName to target the running game (live-applies).
+ (BOOL)hasPerGameINIValue:(nonnull NSString *)section key:(nonnull NSString *)key forISO:(nullable NSString *)isoName NS_SWIFT_NAME(hasPerGameINIValue(_:key:forISO:));
// Presence and value in one read; nil when the per-game INI has no entry.
+ (nullable NSNumber *)perGameINIBoolIfPresent:(nonnull NSString *)section key:(nonnull NSString *)key forISO:(nullable NSString *)isoName NS_SWIFT_NAME(perGameINIBoolIfPresent(_:key:forISO:));
+ (int)getPerGameINIInt:(nonnull NSString *)section key:(nonnull NSString *)key defaultValue:(int)def forISO:(nullable NSString *)isoName NS_SWIFT_NAME(getPerGameINIInt(_:key:defaultValue:forISO:));
+ (BOOL)getPerGameINIBool:(nonnull NSString *)section key:(nonnull NSString *)key defaultValue:(BOOL)def forISO:(nullable NSString *)isoName NS_SWIFT_NAME(getPerGameINIBool(_:key:defaultValue:forISO:));
+ (float)getPerGameINIFloat:(nonnull NSString *)section key:(nonnull NSString *)key defaultValue:(float)def forISO:(nullable NSString *)isoName NS_SWIFT_NAME(getPerGameINIFloat(_:key:defaultValue:forISO:));
+ (nonnull NSString *)getPerGameINIString:(nonnull NSString *)section key:(nonnull NSString *)key defaultValue:(nonnull NSString *)def forISO:(nullable NSString *)isoName NS_SWIFT_NAME(getPerGameINIString(_:key:defaultValue:forISO:));
+ (void)setPerGameINIInt:(nonnull NSString *)section key:(nonnull NSString *)key value:(int)value forISO:(nullable NSString *)isoName NS_SWIFT_NAME(setPerGameINIInt(_:key:value:forISO:));
+ (void)setPerGameINIBool:(nonnull NSString *)section key:(nonnull NSString *)key value:(BOOL)value forISO:(nullable NSString *)isoName NS_SWIFT_NAME(setPerGameINIBool(_:key:value:forISO:));
+ (void)setPerGameINIFloat:(nonnull NSString *)section key:(nonnull NSString *)key value:(float)value forISO:(nullable NSString *)isoName NS_SWIFT_NAME(setPerGameINIFloat(_:key:value:forISO:));
+ (void)setPerGameINIString:(nonnull NSString *)section key:(nonnull NSString *)key value:(nonnull NSString *)value forISO:(nullable NSString *)isoName NS_SWIFT_NAME(setPerGameINIString(_:key:value:forISO:));
+ (void)deletePerGameINIValue:(nonnull NSString *)section key:(nonnull NSString *)key forISO:(nullable NSString *)isoName NS_SWIFT_NAME(deletePerGameINIValue(_:key:forISO:));
+ (BOOL)hasPerGameINIValueForCurrentGame:(nonnull NSString *)section key:(nonnull NSString *)key NS_SWIFT_NAME(hasPerGameINIValueForCurrentGame(_:key:));
+ (BOOL)getPerGameINIBoolForCurrentGame:(nonnull NSString *)section key:(nonnull NSString *)key defaultValue:(BOOL)def NS_SWIFT_NAME(getPerGameINIBoolForCurrentGame(_:key:defaultValue:));

// Identity the accessors above key on for the running game, or "" when there isn't
// one. Reads VM state only.
+ (nonnull NSString *)perGameIdentityKeyForCurrentGame;

// PNACH cheats/patches (pass nil for isoName to target the running game)
+ (nullable NSString *)pnachPathForISO:(nullable NSString *)isoName asCheat:(BOOL)asCheat NS_SWIFT_NAME(pnachPath(forISO:asCheat:));
// The patches ARMSX2 ships for a game; nil without any.
+ (nullable NSString *)bundledPatchesForISO:(nullable NSString *)isoName NS_SWIFT_NAME(bundledPatches(forISO:));
+ (void)reloadPatches;

// Per-game patch/cheat enable lists (stored in the per-game INI under [Cheats]/Enable
// and [Patches]/Enable, matching the PCSX2 patch loader). Used by the Cheats & Patches
// manager to toggle named patch entries without rewriting .pnach files. Pass nil for isoName to target the running game.
+ (nonnull NSArray<NSString *> *)patchEnableListForISO:(nullable NSString *)isoName
                                               section:(nonnull NSString *)section
                                                   key:(nonnull NSString *)key
        NS_SWIFT_NAME(patchEnableList(forISO:section:key:));
+ (void)setPatchEnableList:(nonnull NSArray<NSString *> *)values
                    forISO:(nullable NSString *)isoName
                   section:(nonnull NSString *)section
                       key:(nonnull NSString *)key
        NS_SWIFT_NAME(setPatchEnableList(_:forISO:section:key:));

@end

typedef NS_ENUM(NSInteger, ARMSX2ChdCompression) {
    ARMSX2ChdCompressionFastLoading = 0,
    ARMSX2ChdCompressionSmallest = 1,
};

typedef NS_ENUM(NSInteger, ARMSX2ChdPhase) {
    ARMSX2ChdPhaseCompressing = 0,
    ARMSX2ChdPhaseChecking = 1,
};

typedef NS_ENUM(NSInteger, ARMSX2ChdError) {
    ARMSX2ChdErrorFailed = 1,
    ARMSX2ChdErrorNoSpace = 2,
    ARMSX2ChdErrorCancelled = 3,
    ARMSX2ChdErrorExists = 4,
};

extern NSString *_Nonnull const ARMSX2ChdErrorDomain;

@interface ARMSX2Bridge (Chd)

/// The CHD a game file converts to: same folder, same name.
+ (nonnull NSString *)chdPathForGameAtPath:(nonnull NSString *)path;
/// Predicted CHD size from sample parts of the disc, or 0 when the file cannot be converted.
+ (unsigned long long)estimateChdBytesForGameAtPath:(nonnull NSString *)path compression:(ARMSX2ChdCompression)compression;
/// Blocks until done. Writes the CHD, reads it back in full against the original, and returns its path.
/// The original is left alone. `progress` returns NO to cancel; threads 0 uses every core.
+ (nullable NSString *)convertGameAtPath:(nonnull NSString *)path
                             compression:(ARMSX2ChdCompression)compression
                                 threads:(NSInteger)threads
                                progress:(nullable BOOL (^)(ARMSX2ChdPhase phase, double fraction))progress
                                   error:(NSError * _Nullable * _Nullable)error;
+ (BOOL)deleteGameFileAtPath:(nonnull NSString *)path error:(NSError * _Nullable * _Nullable)error;
/// Moves the favourite and the remembered boot game from one library key (bootName) to another.
+ (void)moveGameKeyFrom:(nonnull NSString *)oldKey to:(nonnull NSString *)newKey;
/// Keep Both: the CHD gets the original's favourite too.
+ (void)copyFavoriteFrom:(nonnull NSString *)oldKey to:(nonnull NSString *)newKey;

@end

@interface ARMSX2Bridge (TexturePacks)

// Runtime disc identity
+ (nonnull NSString *)currentDiscIdentity;
// The running game's GameDB title, or "" with no game.
+ (nonnull NSString *)currentGameTitle;
// The folder name the texture loader reads, unlike currentDiscIdentity which normalizes it.
+ (nonnull NSString *)currentTextureSerial;
+ (void)reloadTextureReplacements;
// Unpacks a zip or tar.zst of replacement textures into textures/<serial>/replacements and returns the
// serial: `serial` if set, else a serial folder in the archive, else its file name, else fallbackSerial.
+ (nullable NSString *)installTexturePackAtURL:(nonnull NSURL *)archiveURL serial:(nonnull NSString *)forcedSerial fallbackSerial:(nonnull NSString *)fallbackSerial error:(NSError * _Nullable * _Nullable)error;

@end

@interface ARMSX2Bridge (SaveStates)

// Save states
+ (BOOL)hasValidSaveStateGame;
/// Stays YES while the game is paused: the countdown after a write only runs while the game does.
+ (BOOL)isWritingMemoryCard;
+ (nonnull NSArray<ARMSX2SaveStateSlotInfo *> *)saveStateSlots;
/// Every game's state files are in it, named "SERIAL (CRC).NN.p2s".
+ (nonnull NSString *)saveStateDirectory;
+ (nullable NSData *)saveStatePreviewPNGAtPath:(nonnull NSString *)path NS_SWIFT_NAME(saveStatePreviewPNG(atPath:));
/// `backupToken` names the older state the save moved to .backup, or is nil when the slot was empty.
/// `problem`, here and in the load and undo below, is the text for the player when the reason is known.
+ (void)saveStateToSlot:(NSInteger)slot
             completion:(nullable void (^)(BOOL saved, NSString *_Nullable backupToken, NSString *_Nullable problem))completion
    NS_SWIFT_NAME(saveState(toSlot:completion:));
/// Writes the Auto-save slot. It skips a paused game, unless `leaving`, and any moment a memory card
/// or the live preview is at work, and then reports NO.
+ (void)logAutoSaveSkipped:(nonnull NSString *)reason;
+ (void)autoSaveLeavingGame:(BOOL)leaving completion:(nullable ARMSX2SaveStateCompletion)completion
    NS_SWIFT_NAME(autoSave(leavingGame:completion:));
/// Refuses when the slot's file is no longer the one last shown. With `keepingUndo`, the moment
/// before the load is saved to `undoPath` first, and the load is skipped if that fails.
+ (void)loadStateFromSlot:(NSInteger)slot
         expectedModified:(nullable NSDate *)expectedModified
              keepingUndo:(BOOL)keepingUndo
               completion:(nullable void (^)(BOOL loaded, NSString *_Nullable undoPath, NSString *_Nullable problem))completion
    NS_SWIFT_NAME(loadState(fromSlot:expectedModified:keepingUndo:completion:));
/// Saves this moment for `undoLoadState`, and gives nil if that fails.
+ (void)saveTemporaryState:(nonnull void (^)(NSString *_Nullable path))completion NS_SWIFT_NAME(saveTemporaryState(completion:));
+ (void)undoLoadStateFromPath:(nonnull NSString *)path completion:(nullable void (^)(BOOL loaded, NSString *_Nullable problem))completion NS_SWIFT_NAME(undoLoadState(fromPath:completion:));
/// Plays on just until a paused game has drawn a state that was just loaded: many games draw every second or third frame.
+ (void)stepFrames;
+ (void)discardUndoLoadStateAtPath:(nonnull NSString *)path NS_SWIFT_NAME(discardUndoLoadState(atPath:));
/// Delete holds the state beside the slot until `finishDeletingSaveStateInSlot`, so it can be undone.
+ (void)deleteSaveStateInSlot:(NSInteger)slot completion:(nullable ARMSX2SaveStateCompletion)completion NS_SWIFT_NAME(deleteSaveState(inSlot:completion:));
+ (void)restoreDeletedSaveStateInSlot:(NSInteger)slot completion:(nullable ARMSX2SaveStateCompletion)completion NS_SWIFT_NAME(restoreDeletedSaveState(inSlot:completion:));
+ (void)finishDeletingSaveStateInSlot:(NSInteger)slot NS_SWIFT_NAME(finishDeletingSaveState(inSlot:));
+ (void)undoSaveOverInSlot:(NSInteger)slot backupToken:(nonnull NSString *)backupToken completion:(nullable ARMSX2SaveStateCompletion)completion NS_SWIFT_NAME(undoSaveOver(inSlot:backupToken:completion:));
/// Seconds played in the running game: the played-time file plus this session.
+ (double)currentGamePlayedSeconds;

@end

@interface ARMSX2Bridge (MemoryCards)

// The first PSV, PSU, PS2 or MC2 file in a ZIP.
+ (nullable NSData *)saveFileInArchive:(nonnull NSURL *)archiveURL
    NS_SWIFT_NAME(saveFile(inArchive:));

// Extracts the first .ps2 file from a ZIP into the memory-card directory.
+ (nullable NSString *)extractMemoryCardArchiveAtURL:(nonnull NSURL *)archiveURL
    NS_SWIFT_NAME(extractMemoryCardArchive(at:));
+ (nullable NSString *)extractMemoryCardArchiveAtURL:(nonnull NSURL *)archiveURL toDirectory:(nonnull NSString *)memcardDir
    NS_SWIFT_NAME(extractMemoryCardArchive(at:toDirectory:));

// Memory card management
+ (nonnull NSString *)memoryCardDirectory;
+ (nonnull NSArray<NSString *> *)availableMemoryCards;
+ (nullable NSString *)memoryCardNameForSlot:(NSInteger)slot NS_SWIFT_NAME(memoryCardName(forSlot:));
+ (void)setMemoryCardName:(nonnull NSString *)name forSlot:(NSInteger)slot enabled:(BOOL)enabled NS_SWIFT_NAME(setMemoryCard(name:forSlot:enabled:));
+ (BOOL)createMemoryCardNamed:(nonnull NSString *)name sizeMB:(NSInteger)sizeMB folder:(BOOL)folder NS_SWIFT_NAME(createMemoryCard(named:sizeMB:folder:));
+ (BOOL)deleteMemoryCardNamed:(nonnull NSString *)name NS_SWIFT_NAME(deleteMemoryCard(named:));

/// No game is running, starting or stopping, so nothing holds a card open. Any thread.
+ (BOOL)areMemoryCardsClosed;
/// The 8 MB file card at `source` as a folder card at `destination`, or a formatted folder card as an 8 MB file
/// card. `destination` must not exist. A save with no place on the new card is left out: compare the two after.
/// Blocks for a moment, so never from the main thread.
+ (BOOL)convertMemoryCardAtPath:(nonnull NSString *)source toPath:(nonnull NSString *)destination NS_SWIFT_NAME(convertMemoryCard(atPath:toPath:));
/// Keeps a formatted card as it is now in memcard-backups. NO when nothing was kept. Blocks, as above.
+ (BOOL)backUpMemoryCardAtPath:(nonnull NSString *)path NS_SWIFT_NAME(backUpMemoryCard(atPath:));
/// Newest first.
+ (nonnull NSArray<ARMSX2MemoryCardBackup *> *)memoryCardBackupsForCardNamed:(nonnull NSString *)name NS_SWIFT_NAME(memoryCardBackups(forCard:));
// The core makes backups when a game starts.
+ (nonnull NSArray<NSString *> *)memoryCardsWithBackups;
/// These two return what went wrong, and refuse while a game is open. They block, so never from the main thread.
/// Makes no second copy when the newest backup already matches the card.
+ (nullable NSString *)backUpMemoryCard:(nonnull NSString *)name NS_SWIFT_NAME(backUpMemoryCard(_:));
+ (nullable NSString *)restoreMemoryCardBackup:(nonnull NSString *)path ofCard:(nonnull NSString *)name NS_SWIFT_NAME(restoreMemoryCardBackup(_:of:));

// One zip of every memory card and save state, or of one card. These block and refuse while a game is open too.
/// After a problem or a cancel there is no file.
+ (nonnull ARMSX2SavesResult *)writeSavesToPath:(nonnull NSString *)path card:(nullable NSString *)card freeBytes:(int64_t)freeBytes progress:(nonnull NSProgress *)progress NS_SWIFT_NAME(writeSaves(toPath:card:freeBytes:progress:));
/// `staging` is a new folder on the same volume for the files that are not checked yet.
+ (nonnull ARMSX2SavesResult *)restoreSavesFromPath:(nonnull NSString *)path staging:(nonnull NSString *)staging freeBytes:(int64_t)freeBytes progress:(nonnull NSProgress *)progress NS_SWIFT_NAME(restoreSaves(fromPath:staging:freeBytes:progress:));

@end

@interface ARMSX2Bridge (RetroAchievements)

// RetroAchievements
+ (nonnull NSDictionary<ARMSX2RAStateKey, id> *)retroAchievementsState;
+ (nonnull NSArray<NSDictionary<ARMSX2RAStateKey, id> *> *)retroAchievementsForCurrentGame;
+ (nonnull NSDictionary<ARMSX2RAStateKey, id> *)retroAchievementsIndicators;
+ (nonnull NSArray<NSDictionary<ARMSX2RAStateKey, id> *> *)retroAchievementsSubsets;
+ (nonnull NSArray<NSDictionary<ARMSX2RAStateKey, id> *> *)retroAchievementsLeaderboards;
// first 0 fetches the entries around the player. The completion runs on the main queue.
+ (void)fetchRetroAchievementsLeaderboard:(NSInteger)leaderboardId first:(NSInteger)first count:(NSInteger)count completion:(nonnull ARMSX2RetroAchievementsLeaderboardCompletion)completion NS_SWIFT_NAME(fetchRetroAchievementsLeaderboard(id:first:count:completion:));
+ (void)fetchRetroAchievementsProgressForImage:(nonnull NSString *)path completion:(void (^ _Nonnull)(NSDictionary<ARMSX2RAStateKey, id> * _Nullable progress))completion NS_SWIFT_NAME(fetchRetroAchievementsProgress(forImage:completion:));
+ (nullable ARMSX2RetroAchievementsToastInfo *)consumePendingRetroAchievementsNotification;
+ (BOOL)isRetroAchievementsHardcoreActive;
+ (void)setRetroAchievementsEnabled:(BOOL)enabled;
+ (void)setRetroAchievementsHardcore:(BOOL)enabled;
+ (void)setRetroAchievementsNotifications:(BOOL)enabled;
+ (void)setRetroAchievementsLeaderboards:(BOOL)enabled;
+ (void)setRetroAchievementsOverlays:(BOOL)enabled;
// key is the [Achievements] ini key: LBOverlays, SoundEffects, BonusSets, EncoreMode, SpectatorMode or UnofficialTestMode.
+ (void)setRetroAchievementsSetting:(nonnull NSString *)key enabled:(BOOL)enabled NS_SWIFT_NAME(setRetroAchievementsSetting(_:enabled:));
// 0 top left to 8 bottom right, row by row.
+ (void)setRetroAchievementsOverlayPosition:(int)position NS_SWIFT_NAME(setRetroAchievementsOverlayPosition(_:));
// The sets RetroAchievements loads with a disc, as {"sets":[{"id","gameId","type","title"}]}; empty without an answer.
+ (void)fetchRetroAchievementsSetsForImage:(nonnull NSString *)path completion:(void (^ _Nonnull)(NSString * _Nonnull json))completion NS_SWIFT_NAME(fetchRetroAchievementsSets(forImage:completion:));
// NotificationsDuration or LeaderboardsDuration, in seconds; the core clamps it to 3...30.
+ (void)setRetroAchievementsDuration:(nonnull NSString *)key seconds:(int)seconds NS_SWIFT_NAME(setRetroAchievementsDuration(_:seconds:));
+ (void)loginRetroAchievementsWithUsername:(nonnull NSString *)username password:(nonnull NSString *)password completion:(nullable ARMSX2RetroAchievementsCompletion)completion NS_SWIFT_NAME(loginRetroAchievements(username:password:completion:));
+ (void)logoutRetroAchievements;

@end

@interface ARMSX2Bridge (GSCapture)
/// Queues a quiet GS dump to `<base>.gs.zip`; blocks, and opens only while the game runs. NO if a dump is open.
+ (BOOL)queueGSCaptureToBase:(nonnull NSString *)base frames:(NSInteger)frames NS_SWIFT_NAME(queueGSCapture(toBase:frames:));
/// {phase, vsyncsToOpen, vsyncsToRecorded}; phase 0 idle, 1 queued, 2 recording, 3 packing, 4 done. Any thread.
+ (nonnull NSArray<NSNumber *> *)gsCaptureStatus;
/// Ends a capture; `discard` closes an open dump at once instead of at its next frame.
+ (void)stopGSCaptureDiscarding:(BOOL)discard NS_SWIFT_NAME(stopGSCapture(discarding:));
/// While YES every port reads a neutral pad, from the next frame.
+ (void)setGSCapturePadNeutral:(BOOL)neutral NS_SWIFT_NAME(setGSCapturePadNeutral(_:));
/// Mutes the game while YES, then restores the earlier mute.
+ (void)setGSCaptureAudioMuted:(BOOL)muted NS_SWIFT_NAME(setGSCaptureAudioMuted(_:));
/// Unpacks a capture's .gs.zip into `folder` with the driver report scrubbed; nil on failure.
+ (nullable NSArray<NSString *> *)unpackGSCapture:(nonnull NSString *)zipPath into:(nonnull NSString *)folder NS_SWIFT_NAME(unpackGSCapture(_:into:));
/// Saves a report state to `path`: 0 saved, 1 memory card busy, 2 failed. Blocks.
+ (NSInteger)saveReportStateToPath:(nonnull NSString *)path NS_SWIFT_NAME(saveReportState(toPath:));
/// Loads a report state. NO in hardcore, for a busy memory card or another game. Blocks.
+ (BOOL)loadReportStateFromPath:(nonnull NSString *)path NS_SWIFT_NAME(loadReportState(fromPath:));
/// The frame of the game's last memory card write; it changes whenever the game writes a card.
+ (uint32_t)memoryCardLastWriteFrame;
/// Short hash of the commit the app was built from.
+ (nonnull NSString *)appCommit;
@end

@interface ARMSX2Bridge (Diagnostics)
+ (nonnull NSString *)defaultSettingsINIText;
// Stores the three [Logging] verbose keys and applies them to the running core now.
+ (void)setVerboseLogging:(BOOL)enabled;
// Fires once within 3 seconds with a PNG of the last presented frame, or nil.
+ (void)capturePausedFrameWithCompletion:(nonnull void (^)(NSData *_Nullable png))completion;

@end
