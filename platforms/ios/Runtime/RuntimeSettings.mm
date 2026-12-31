// RuntimeSettings.mm — repair, migrate and sanitize helpers for the base settings
// SPDX-License-Identifier: GPL-3.0+

#import <UIKit/UIKit.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/Darwin/DarwinMisc.h"

#include "pcsx2/Achievements.h"
#include "pcsx2/Config.h"          // EmuConfig, GSConfig
#include "pcsx2/GameList.h"
#include "pcsx2/Host.h"
#include "pcsx2/SIO/Memcard/MemoryCardFile.h"
#include "pcsx2/VMManager.h"

#import "ARMSX2BridgeInternal.h"
#include "IOSRuntime.h"

void ARMSX2EnsureIOSSpeedhackDefaults(SettingsInterface* si)
{
    if (!si)
        return;

    bool changed = false;
    if (!si->ContainsValue("EmuCore/Speedhacks", "WaitLoop")) {
        si->SetBoolValue("EmuCore/Speedhacks", "WaitLoop", true);
        changed = true;
    }
    if (!si->ContainsValue("EmuCore/Speedhacks", "IntcStat")) {
        si->SetBoolValue("EmuCore/Speedhacks", "IntcStat", true);
        changed = true;
    }
    if (!si->ContainsValue("EmuCore/Speedhacks", "vuFlagHack")) {
        si->SetBoolValue("EmuCore/Speedhacks", "vuFlagHack", true);
        changed = true;
    }
    if (!si->ContainsValue("EmuCore/Speedhacks", "vu1Instant")) {
        si->SetBoolValue("EmuCore/Speedhacks", "vu1Instant", true);
        changed = true;
    }
    // Without JIT, VU1 with exact math is too slow for most games, and at launch the app can't know yet
    // whether it gets JIT. Runs once.
    if (!si->GetBoolValue("ARMSX2iOS/Migrations", "FastVU1V1", false)) {
        si->SetBoolValue("EmuCore/Speedhacks", "vu1FastMath", true);
        si->SetBoolValue("ARMSX2iOS/Migrations", "FastVU1V1", true);
        changed = true;
    }

    // The core's one-time moves of settings whose meaning changed. Among them, the VU1 thread, the
    // IOP thread and the GS split became Auto/On/Off choices, and the on/off keys they replaced go.
    if (VMManager::Internal::MigrateSettings(*si))
        changed = true;

    // This app's own keys for the old MTVU switch. Nothing reads them now.
    static constexpr const char* kRetiredMTVUKeys[][2] = {
        {"EmuCore/Speedhacks", "MTVU"},
        {"ARMSX2iOS/Speedhacks", "ManualMTVU"},
        {"ARMSX2iOS/Speedhacks", "ManualMTVUVersion"},
        {"ARMSX2iOS/Migrations", "SpeedhackDefaultsV2"},
    };
    for (const auto& entry : kRetiredMTVUKeys) {
        if (si->ContainsValue(entry[0], entry[1])) {
            si->DeleteValue(entry[0], entry[1]);
            changed = true;
        }
    }

    if (changed)
        si->Save();
}

bool ARMSX2RepairIOSARM64JITSettings(SettingsInterface* si, const char* reason)
{
    if (!si)
        return false;
#ifdef ARMSX2_APP_STORE
    // No recompilers to repair, and the VU1 thread's Auto turns it on by itself.
    return false;
#endif
    if (DarwinMisc::iPSX2_FORCE_EE_INTERP) {
        std::fprintf(stderr,
            "@@IOS_JIT_POLICY@@ reason=%s forced_interp=1 action=skip_recompiler_repair\n",
            reason ? reason : "unknown");
        std::fflush(stderr);
        return false;
    }

    const int coreType = si->GetIntValue("EmuCore/CPU", "CoreType", 2);
    const bool useArm64 = si->GetBoolValue("EmuCore/CPU", "UseArm64Dynarec", coreType == 2);
    const bool enableEE = si->GetBoolValue("EmuCore/CPU/Recompiler", "EnableEE", true);
    const bool enableIOP = si->GetBoolValue("EmuCore/CPU/Recompiler", "EnableIOP", true);
    const bool enableVU0 = si->GetBoolValue("EmuCore/CPU/Recompiler", "EnableVU0", true);
    const bool enableVU1 = si->GetBoolValue("EmuCore/CPU/Recompiler", "EnableVU1", true);
    const bool enableFastmem = si->GetBoolValue("EmuCore/CPU/Recompiler", "EnableFastmem", true);
    const bool manualFastmem = si->GetBoolValue("ARMSX2iOS/Speedhacks", "ManualFastmem", false);
#if TARGET_OS_SIMULATOR
    const bool jitAvailable = false;
#else
    const bool jitAvailable = DarwinMisc::IsJITAvailable();
#endif
    NSString* systemVersion = [[UIDevice currentDevice] systemVersion] ?: @"unknown";
    NSString* deviceModel = [[UIDevice currentDevice] model] ?: @"unknown";
    std::fprintf(stderr,
        "@@IOS_JIT_POLICY@@ reason=%s ios=\"%s\" device=\"%s\" jit_probe=%d core=%d use_arm64=%d ee=%d iop=%d vu0=%d vu1=%d fastmem=%d manual_fastmem=%d\n",
        reason ? reason : "unknown", systemVersion.UTF8String, deviceModel.UTF8String, jitAvailable ? 1 : 0,
        coreType, useArm64 ? 1 : 0, enableEE ? 1 : 0, enableIOP ? 1 : 0,
        enableVU0 ? 1 : 0, enableVU1 ? 1 : 0, enableFastmem ? 1 : 0,
        manualFastmem ? 1 : 0);
    std::fflush(stderr);

    if (!jitAvailable || coreType == 1)
        return false;

    bool changed = false;
    auto setBoolIfNeeded = [&](const char* section, const char* key, bool value) {
        if (si->GetBoolValue(section, key, !value) != value) {
            si->SetBoolValue(section, key, value);
            changed = true;
        }
    };
    auto setIntIfNeeded = [&](const char* section, const char* key, int value) {
        if (si->GetIntValue(section, key, value == 2 ? 0 : 2) != value) {
            si->SetIntValue(section, key, value);
            changed = true;
        }
    };

    setIntIfNeeded("EmuCore/CPU", "CoreType", 2);
    setBoolIfNeeded("EmuCore/CPU", "UseArm64Dynarec", true);
    // July 2026 builds saved all four as off when JIT was missing. The EE Core switch also sets CoreType
    // to 1, so EE off with any other CoreType came from one of those builds.
    if (!enableEE) {
        setBoolIfNeeded("EmuCore/CPU/Recompiler", "EnableEE", true);
        setBoolIfNeeded("EmuCore/CPU/Recompiler", "EnableIOP", true);
        setBoolIfNeeded("EmuCore/CPU/Recompiler", "EnableVU0", true);
        setBoolIfNeeded("EmuCore/CPU/Recompiler", "EnableVU1", true);
    }
    if (!manualFastmem)
        setBoolIfNeeded("EmuCore/CPU/Recompiler", "EnableFastmem", true);

    if (changed) {
        si->Save();
        std::fprintf(stderr,
            "@@CPU_DEFAULT_FIX@@ reason=%s old_core=%d old_arm64=%d old_ee=%d old_iop=%d old_vu0=%d old_vu1=%d old_fastmem=%d new_core=2 new_arm64=1 fastmem=%d\n",
            reason ? reason : "unknown", coreType, useArm64 ? 1 : 0, enableEE ? 1 : 0, enableIOP ? 1 : 0,
            enableVU0 ? 1 : 0, enableVU1 ? 1 : 0, enableFastmem ? 1 : 0,
            si->GetBoolValue("EmuCore/CPU/Recompiler", "EnableFastmem", true) ? 1 : 0);
        std::fflush(stderr);
    }
    return changed;
}

bool ARMSX2GetConfiguredFastBoot()
{
    if (!s_settings_interface)
        return false;

    return Host::GetBaseBoolSettingValue(
        "GameISO", "FastBoot",
        Host::GetBaseBoolSettingValue("EmuCore", "EnableFastBoot", false));
}

// Resolves what an ISO's own settings INI says about its boot: EmuCore/EnableFastBoot, else the
// configured global value, and the BIOS, empty without one or when its file is gone. The core loads the
// BIOS before it reads those settings, so it has to be told before the boot. Global settings are never
// mutated, so a per-game override cannot leak into the global configuration.
ARMSX2BootSettings ARMSX2ResolveBootSettingsForISO(const std::string& isoPath)
{
    ARMSX2BootSettings boot{ARMSX2GetConfiguredFastBoot(), {}};
    if (isoPath.empty())
        return boot;

    GameList::Entry entry;
    if (!GameList::PopulateEntryFromPath(isoPath, &entry) || entry.crc == 0)
        return boot;

    const std::string serial = (entry.type == GameList::EntryType::ELF) ? std::string() : entry.serial;
    INISettingsInterface si(ARMSX2PerGameSettingsPath(serial, entry.crc));
    if (!si.Load())
        return boot;

    boot.fast_boot = si.GetBoolValue("EmuCore", "EnableFastBoot", boot.fast_boot);
    const std::string bios = si.GetStringValue("Filenames", "BIOS", "");
    if (!bios.empty() && FileSystem::FileExists(Path::Combine(EmuFolders::Bios, bios).c_str()))
        boot.bios = bios;
    return boot;
}

#ifndef ARMSX2_APP_STORE
int ARMSX2GetIOSMajorVersion()
{
    NSOperatingSystemVersion version = [[NSProcessInfo processInfo] operatingSystemVersion];
    return static_cast<int>(version.majorVersion);
}

const char* ARMSX2DefaultJITScriptProtocol()
{
    return ARMSX2GetIOSMajorVersion() >= 26 ? "universal" : "legacy";
}

std::string ARMSX2NormalizeJITScriptProtocol(std::string jitProtocol)
{
    std::transform(jitProtocol.begin(), jitProtocol.end(), jitProtocol.begin(), ::tolower);
    if (jitProtocol == "utm-dolphin" || jitProtocol == "utm_dolphin")
        return "legacy";
    if (jitProtocol == "legacy" || jitProtocol == "universal")
        return jitProtocol;
    return {};
}

void ARMSX2MigrateJITScriptProtocolForIOS(SettingsInterface* si, const char* reason)
{
    if (!si)
        return;

    const int iosMajor = ARMSX2GetIOSMajorVersion();
    const char* defaultProtocol = ARMSX2DefaultJITScriptProtocol();
    const bool hadProtocol = si->ContainsValue("ARMSX2iOS/JIT", "ScriptProtocol");
    const bool migrated = si->GetBoolValue("ARMSX2iOS/Migrations", "JITScriptProtocolByOSV1", false);
    const std::string currentProtocol = ARMSX2NormalizeJITScriptProtocol(
        si->GetStringValue("ARMSX2iOS/JIT", "ScriptProtocol", defaultProtocol));

    if (!hadProtocol || (!migrated && iosMajor > 0 && iosMajor < 26 && currentProtocol == "universal")) {
        si->SetStringValue("ARMSX2iOS/JIT", "ScriptProtocol", defaultProtocol);
        si->SetBoolValue("ARMSX2iOS/Migrations", "JITScriptProtocolByOSV1", true);
        si->Save();
        std::fprintf(stderr,
            "@@JIT_PROTOCOL_MIGRATE@@ reason=%s ios_major=%d had=%d from=%s to=%s\n",
            reason ? reason : "unknown", iosMajor, hadProtocol ? 1 : 0, currentProtocol.c_str(), defaultProtocol);
        std::fflush(stderr);
        return;
    }

    if (!migrated) {
        si->SetBoolValue("ARMSX2iOS/Migrations", "JITScriptProtocolByOSV1", true);
        si->Save();
    }
}

std::string ARMSX2ResolveJITScriptProtocol()
{
    std::string jitProtocol = ARMSX2DefaultJITScriptProtocol();
    if (s_settings_interface)
    {
        jitProtocol = ARMSX2NormalizeJITScriptProtocol(
            Host::GetBaseStringSettingValue("ARMSX2iOS/JIT", "ScriptProtocol", ARMSX2DefaultJITScriptProtocol()));
        if (jitProtocol != "legacy" && jitProtocol != "universal")
            jitProtocol = Host::GetBaseBoolSettingValue(
                "ARMSX2iOS/JIT", "UseUniversalJITScript", ARMSX2GetIOSMajorVersion() >= 26) ? "universal" : "legacy";
    }
    return jitProtocol;
}

void ARMSX2ApplyJITScriptProtocol(const char* reason)
{
    const std::string jitProtocol = ARMSX2ResolveJITScriptProtocol();
    setenv("ARMSX2_JIT_PROTOCOL", jitProtocol.c_str(), 1);
    std::fprintf(stderr, "@@JIT_PROTOCOL_SELECTED@@ reason=%s ios_major=%d protocol=%s\n",
        reason ? reason : "unknown", ARMSX2GetIOSMajorVersion(), jitProtocol.c_str());
    std::fflush(stderr);
}
#endif

void ARMSX2DisableRetroAchievementsHardcoreForIOS(SettingsInterface* si, const char* reason)
{
    if (!si)
        return;

    const bool was_hardcore = si->GetBoolValue("Achievements", "ChallengeMode", false);
    si->SetBoolValue("Achievements", "ChallengeMode", false);

    if (was_hardcore) {
        Console.Warning("@@RA_IOS_HARDCORE_DISABLED@@ reason=%s",
            reason ? reason : "unknown");
    }
}

void ARMSX2IOSApplyRetroAchievementsOverlayDefaults(SettingsInterface* si, const char* reason)
{
    if (!si)
        return;

    // Only fill in missing keys: the player's own switches and positions survive a relaunch.
    // Trackers sit left, clear of the perf OSD; popups at top-center, clear of the touch pad.
    if (!si->ContainsValue("Achievements", "OverlayPosition")) {
        si->SetIntValue("Achievements", "OverlayPosition", static_cast<int>(AchievementOverlayPosition::TopLeft));
        EmuConfig.Achievements.OverlayPosition = AchievementOverlayPosition::TopLeft;
    }
    if (!si->ContainsValue("Achievements", "NotificationPosition")) {
        si->SetIntValue("Achievements", "NotificationPosition", static_cast<int>(OsdOverlayPos::TopCenter));
        EmuConfig.Achievements.NotificationPosition = OsdOverlayPos::TopCenter;
    }
}

bool ARMSX2IOSPathIsInsideRoot(const std::string& path, const std::string& root)
{
    return path == root || path.starts_with(root + "/");
}

bool ARMSX2IOSPathContainsContainerFragment(const std::string& path)
{
    return path.find("Data/Application/") != std::string::npos;
}

std::string ARMSX2IOSResolveFolderPath(const std::string& root, const std::string& value)
{
    return Path::IsAbsolute(value) ? value : Path::Combine(root, value);
}

NSInteger ARMSX2IOSCopyDirectoryContentsIfPresent(const std::string& source, const std::string& destination)
{
    if (source.empty() || destination.empty() || source == destination)
        return 0;

    @autoreleasepool {
        NSFileManager* fm = [NSFileManager defaultManager];
        NSString* sourcePath = [NSString stringWithUTF8String:source.c_str()];
        NSString* destinationPath = [NSString stringWithUTF8String:destination.c_str()];
        if (!sourcePath || !destinationPath)
            return 0;

        BOOL sourceIsDirectory = NO;
        if (![fm fileExistsAtPath:sourcePath isDirectory:&sourceIsDirectory] || !sourceIsDirectory)
            return 0;

        NSError* createError = nil;
        [fm createDirectoryAtPath:destinationPath withIntermediateDirectories:YES attributes:nil error:&createError];
        if (createError)
            NSLog(@"[ARMSX2 iOS FolderSanitize] destination create failed: %@ -> %@ error=%@",
                  sourcePath, destinationPath, createError.localizedDescription ?: @"unknown");

        NSInteger copied = 0;
        NSDirectoryEnumerator<NSString*>* enumerator = [fm enumeratorAtPath:sourcePath];
        for (NSString* relativePath in enumerator) {
            NSString* itemSource = [sourcePath stringByAppendingPathComponent:relativePath];
            NSString* itemDestination = [destinationPath stringByAppendingPathComponent:relativePath];

            BOOL itemIsDirectory = NO;
            if (![fm fileExistsAtPath:itemSource isDirectory:&itemIsDirectory])
                continue;

            if (itemIsDirectory) {
                [fm createDirectoryAtPath:itemDestination withIntermediateDirectories:YES attributes:nil error:nil];
                continue;
            }

            if ([fm fileExistsAtPath:itemDestination])
                continue;

            [fm createDirectoryAtPath:itemDestination.stringByDeletingLastPathComponent
          withIntermediateDirectories:YES
                           attributes:nil
                                error:nil];

            NSError* copyError = nil;
            if ([fm copyItemAtPath:itemSource toPath:itemDestination error:&copyError]) {
                copied++;
            } else {
                NSLog(@"[ARMSX2 iOS FolderSanitize] copy failed: %@ -> %@ error=%@",
                      itemSource, itemDestination, copyError.localizedDescription ?: @"unknown");
            }
        }

        return copied;
    }
}

void ARMSX2IOSSanitizeFolderSettings(SettingsInterface* si, const std::string& dataRoot, const char* reason)
{
    if (!si)
        return;

    struct FolderDefault
    {
        const char* key;
        const char* value;
        bool settingsRoot;
    };

    static constexpr FolderDefault defaults[] = {
        {"Bios", "bios", false},
        {"Snapshots", "snaps", false},
        {"Savestates", "sstates", false},
        {"MemoryCards", "memcards", false},
        {"Logs", "logs", false},
        {"Cheats", "cheats", false},
        {"Patches", "patches", false},
        {"Covers", "covers", false},
        {"GameSettings", "gamesettings", false},
        {"UserResources", "resources", false},
        {"Cache", "cache", false},
        {"Textures", "textures", false},
        {"InputProfiles", "inputprofiles", false},
        {"DebuggerLayouts", "debuggerlayouts", true},
        {"DebuggerSettings", "debuggersettings", true},
    };

    const std::string settingsRoot = Path::Combine(dataRoot, "inis");
    bool changed = false;

    for (const FolderDefault& entry : defaults) {
        std::string rawValue;
        if (!si->GetStringValue("Folders", entry.key, &rawValue) || rawValue.empty())
            continue;

        const std::string& root = entry.settingsRoot ? settingsRoot : dataRoot;
        const std::string resolved = ARMSX2IOSResolveFolderPath(root, rawValue);
        const bool rawAbsolute = Path::IsAbsolute(rawValue);
        const bool containerPath = ARMSX2IOSPathContainsContainerFragment(rawValue);
        const bool stale = (!rawAbsolute && containerPath) ||
            (rawAbsolute && containerPath && !ARMSX2IOSPathIsInsideRoot(resolved, root));

        if (!stale)
            continue;

        const std::string migratedPath = Path::Combine(root, entry.value);
        const NSInteger copied = ARMSX2IOSCopyDirectoryContentsIfPresent(resolved, migratedPath);
        si->SetStringValue("Folders", entry.key, entry.value);
        changed = true;

        std::fprintf(stderr,
            "@@IOS_FOLDER_SANITIZE@@ reason=%s key=%s old=\"%s\" resolved=\"%s\" default=\"%s\" copied=%ld\n",
            reason ? reason : "unknown", entry.key, rawValue.c_str(), resolved.c_str(),
            entry.value, static_cast<long>(copied));
        std::fflush(stderr);
    }

    if (changed)
        si->Save();
}

void ARMSX2IOSLogMemoryCardConfig(const char* reason)
{
    std::fprintf(stderr, "@@IOS_MEMCARD_DIR@@ reason=%s path=\"%s\"\n",
        reason ? reason : "unknown", EmuFolders::MemoryCards.c_str());

    constexpr size_t numMemoryCardSlots = sizeof(EmuConfig.Mcd) / sizeof(EmuConfig.Mcd[0]);
    for (size_t slot = 0; slot < numMemoryCardSlots; slot++) {
        const auto& card = EmuConfig.Mcd[slot];
        const std::string path = card.Filename.empty() ? std::string() : EmuConfig.FullpathToMcd(static_cast<uint>(slot));
        const bool existsFile = !path.empty() && FileSystem::FileExists(path.c_str());
        const bool existsDirectory = !path.empty() && FileSystem::DirectoryExists(path.c_str());
        const s64 size = existsFile ? FileSystem::GetPathFileSize(path.c_str()) : -1;
        const bool formatted = existsFile ? FileMcd_IsMemoryCardFormatted(path) : false;

        std::fprintf(stderr,
            "@@IOS_MEMCARD_SLOT@@ reason=%s slot=%zu enabled=%d type=%d name=\"%s\" path=\"%s\" file=%d dir=%d size=%lld formatted=%d hardcore_pref=%d hardcore_active=%d\n",
            reason ? reason : "unknown",
            slot + 1,
            card.Enabled ? 1 : 0,
            static_cast<int>(card.Type),
            card.Filename.c_str(),
            path.c_str(),
            existsFile ? 1 : 0,
            existsDirectory ? 1 : 0,
            static_cast<long long>(size),
            formatted ? 1 : 0,
            EmuConfig.Achievements.HardcoreMode ? 1 : 0,
            Achievements::IsHardcoreModeActive() ? 1 : 0);
    }

    std::fflush(stderr);
}

float ARMSX2SanitizedNominalScalar(float scalar)
{
    if (!std::isfinite(scalar))
        return 1.0f;

    return std::clamp(scalar, 0.05f, 10.0f);
}

void ARMSX2SanitizeFrameLimiterConfig(const char* reason)
{
    if (!s_settings_interface)
        return;

    const float raw = Host::GetBaseFloatSettingValue("Framerate", "NominalScalar", 1.0f);
    const float sanitized = ARMSX2SanitizedNominalScalar(raw);
    if (std::fabs(raw - sanitized) > 0.001f) {
        Console.Warning("@@FRAMELIMIT@@ clamping unsupported NominalScalar %.3f -> %.3f reason=%s",
            raw, sanitized, reason ? reason : "unknown");
        Host::SetBaseFloatSettingValue("Framerate", "NominalScalar", sanitized);
        Host::CommitBaseSettingChanges();
    }

    EmuConfig.EmulationSpeed.NominalScalar = sanitized;
}

void ARMSX2SetIOSOsdFlags(bool show_fps, bool show_vps, bool show_speed, bool show_cpu,
    bool show_gpu, bool show_resolution, bool show_gs_stats, bool show_indicators,
    bool show_settings, bool show_inputs, bool show_frame_times, bool show_version,
    bool show_hardware_info)
{
    // EmuConfig only: GSConfig belongs to the GS thread, its bitfields share a word, and this
    // runs on the caller's thread (UIKit at scene connect), so a write there races the GS thread.
    // Nothing is lost: ImGuiOverlays copies EmuConfig.GS into GSConfig every frame before it draws.
    EmuConfig.GS.OsdShowFPS = show_fps;
    EmuConfig.GS.OsdShowVPS = show_vps;
    EmuConfig.GS.OsdShowSpeed = show_speed;
    EmuConfig.GS.OsdShowCPU = show_cpu;
    EmuConfig.GS.OsdShowGPU = show_gpu;
    EmuConfig.GS.OsdShowResolution = show_resolution;
    EmuConfig.GS.OsdShowGSStats = show_gs_stats;
    EmuConfig.GS.OsdShowIndicators = show_indicators;
    EmuConfig.GS.OsdShowSettings = show_settings;
    EmuConfig.GS.OsdShowInputs = show_inputs;
    EmuConfig.GS.OsdShowFrameTimes = show_frame_times;
    EmuConfig.GS.OsdShowVersion = show_version;
    EmuConfig.GS.OsdShowHardwareInfo = show_hardware_info;
    EmuConfig.GS.OsdShowInputRec = false;
}

void ARMSX2ApplyIOSOsdPresetFromConfig(const char* reason)
{
    if (!s_settings_interface)
        return;

    ARMSX2SetIOSOsdFlags(
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowFPS", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowVPS", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowSpeed", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowCPU", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowGPU", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowResolution", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowGSStats", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowIndicators", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowSettings", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowInputs", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowFrameTimes", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowVersion", false),
        Host::GetBaseBoolSettingValue("EmuCore/GS", "OsdShowHardwareInfo", false));

    int position = Host::GetBaseIntSettingValue("EmuCore/GS", "OsdPerformancePos", static_cast<int>(OsdOverlayPos::TopRight));
    if (position == static_cast<int>(OsdOverlayPos::TopCenter))
        position = static_cast<int>(OsdOverlayPos::TopRight);
    // Not mirrored per frame like the flags above, so it has to be pushed, but not from here: one
    // caller is the UIKit thread, and MTGS::ApplySettings is for the VM thread. The only call site
    // that runs after the GS opens pushes it there.
    EmuConfig.GS.OsdPerformancePos = static_cast<OsdOverlayPos>(position);
}
