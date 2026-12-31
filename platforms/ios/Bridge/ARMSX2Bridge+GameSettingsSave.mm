// ARMSX2Bridge+GameSettingsSave.mm — per-game settings, write side
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2BridgeInternal.h"

#include "Config.h"
#include "AutoTune/AutoTuneApplier.h"
#include "PerGameOverrides.h"
#include "pcsx2/INISettingsInterface.h"
#include "common/FileSystem.h"
#include "common/Error.h"

#include "IOSRuntime.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string_view>

struct ARMSX2PerGameINIKey {
    const char* section;
    const char* key;
};

// Every key a row in the per-game panel can write. Reset All deletes them, and one of them
// present means the game has its own settings.
static constexpr ARMSX2PerGameINIKey kARMSX2PerGameSettingKeys[] = {
    {"EmuCore", "EnableFastBoot"},
    {"EmuCore", "EnableGameFixes"},
    {"EmuCore", "EnableWideScreenPatches"},
    {"EmuCore", "EnableNoInterlacingPatches"},
    {"EmuCore/CPU", "FPU.Roundmode"},
    {"EmuCore/CPU", "VU0.Roundmode"},
    {"EmuCore/CPU", "VU1.Roundmode"},
    {"EmuCore/CPU/Recompiler", "EnableEE"},
    {"EmuCore/CPU/Recompiler", "EnableIOP"},
    {"EmuCore/CPU/Recompiler", "EnableVU0"},
    {"EmuCore/CPU/Recompiler", "EnableVU1"},
    {"EmuCore/CPU/Recompiler", "fpuOverflow"},
    {"EmuCore/CPU/Recompiler", "fpuExtraOverflow"},
    {"EmuCore/CPU/Recompiler", "fpuFullMode"},
    {"EmuCore/CPU/Recompiler", "vu0Overflow"},
    {"EmuCore/CPU/Recompiler", "vu0ExtraOverflow"},
    {"EmuCore/CPU/Recompiler", "vu0SignOverflow"},
    {"EmuCore/CPU/Recompiler", "vu1Overflow"},
    {"EmuCore/CPU/Recompiler", "vu1ExtraOverflow"},
    {"EmuCore/CPU/Recompiler", "vu1SignOverflow"},
    {"EmuCore/Speedhacks", "EECycleRate"},
    {"EmuCore/Speedhacks", "EECycleSkip"},
    {"EmuCore/Speedhacks", "VU1ThreadChoice"},
    {"EmuCore/Speedhacks", "vu1FastMath"},
    {"EmuCore/Speedhacks", "IOPThreadChoice"},
    {"EmuCore/Speedhacks", "DynamicPacing"},
    {"EmuCore/GS", "GSSplitChoice"},
    {"EmuCore/Gamefixes", "VuAddSubHack"},
    {"EmuCore/Gamefixes", "XgKickHack"},
    {"EmuCore/Gamefixes", "EETimingHack"},
    {"EmuCore/Gamefixes", "InstantDMAHack"},
    {"EmuCore/Gamefixes", "SoftwareRendererFMVHack"},
    {"EmuCore/Gamefixes", "SkipMPEGHack"},
    {"EmuCore/Gamefixes", "OPHFlagHack"},
    {"EmuCore/Gamefixes", "DMABusyHack"},
    {"EmuCore/Gamefixes", "VIF1StallHack"},
    {"EmuCore/Gamefixes", "GIFFIFOHack"},
    {"EmuCore/Gamefixes", "GoemonTlbHack"},
    {"EmuCore/Gamefixes", "IbitHack"},
    {"EmuCore/Gamefixes", "VUSyncHack"},
    {"EmuCore/Gamefixes", "VUOverflowHack"},
    {"EmuCore/Gamefixes", "BlitInternalFPSHack"},
    {"EmuCore/Gamefixes", "FullVU0SyncHack"},
    {"EmuCore/GS", "upscale_multiplier"},
    {"EmuCore/GS", "AspectRatio"},
    {"EmuCore/GS", "CustomAspectRatio"},
    {"EmuCore/GS", "FMVAspectRatioSwitch"},
    {"EmuCore/GS", "filter"},
    {"EmuCore/GS", "hw_mipmap"},
    {"EmuCore/GS", "accurate_blending_unit"},
    {"EmuCore/GS", "deinterlace_mode"},
    {"EmuCore/GS", "TriFilter"},
    {"EmuCore/GS", "Renderer"},
    {"EmuCore/GS", "Upscaler"},
    {"EmuCore/GS", "MetalFXQuality"},
    {"EmuCore/GS", "fxaa"},
    {"EmuCore/GS", "CASMode"},
    {"EmuCore/GS", "CASSharpness"},
    {"EmuCore/GS", "ShadeBoost"},
    {"EmuCore/GS", "ShadeBoost_Brightness"},
    {"EmuCore/GS", "ShadeBoost_Contrast"},
    {"EmuCore/GS", "ShadeBoost_Saturation"},
    {"EmuCore/GS", "ShadeBoost_Gamma"},
    {"EmuCore/GS", "TVShader"},
    {"EmuCore/GS", "ShaderChainEnabled"},
    {"EmuCore/GS", "ShaderChainPresetRef"},
    {"EmuCore/GS", "ShaderChainPreset"},
    {"EmuCore/GS", "MaxAnisotropy"},
    {"EmuCore/GS", "dithering_ps2"},
    {"EmuCore/GS", "pcrtc_offsets"},
    {"EmuCore/GS", "pcrtc_overscan"},
    {"EmuCore/GS", "pcrtc_antiblur"},
    {"EmuCore/GS", "disable_interlace_offset"},
    {"EmuCore/GS", "IntegerScaling"},
    {"EmuCore/GS", "SkipDuplicateFrames"},
    {"EmuCore/GS", "linear_present_mode"},
    {"EmuCore/GS", "StretchY"},
    {"EmuCore/GS", "CropLeft"},
    {"EmuCore/GS", "CropTop"},
    {"EmuCore/GS", "CropRight"},
    {"EmuCore/GS", "CropBottom"},
    {"EmuCore/GS", "TextureUpscale"},
    {"EmuCore/GS", "UserHacks_AutoFlushLevel"},
    {"EmuCore/GS", "HWAccurateAlphaTest"},
    {"EmuCore/GS", "HWAA1"},
    {"EmuCore/GS", "HWDownloadMode"},
    {"EmuCore/GS", "UserHacks"},
    {"EmuCore/GS", "UserHacks_HalfPixelOffset"},
    {"EmuCore/GS", "UserHacks_round_sprite_offset"},
    {"EmuCore/GS", "UserHacks_align_sprite_X"},
    {"EmuCore/GS", "UserHacks_merge_pp_sprite"},
    {"EmuCore/GS", "UserHacks_ForceEvenSpritePosition"},
    {"EmuCore/GS", "UserHacks_TCOffsetX"},
    {"EmuCore/GS", "UserHacks_TCOffsetY"},
    {"EmuCore/GS", "UserHacks_SkipDraw_Start"},
    {"EmuCore/GS", "UserHacks_SkipDraw_End"},
    {"EmuCore/GS", "UserHacks_TextureInsideRt"},
    {"EmuCore/GS", "UserHacks_DisableDepthSupport"},
    {"EmuCore/GS", "UserHacks_CPUCLUTRender"},
    {"EmuCore/GS", "UserHacks_GPUTargetCLUTMode"},
    {"EmuCore/GS", "LoadTextureReplacements"},
    {"EmuCore/GS", "LoadTextureReplacementsAsync"},
    {"EmuCore/GS", "PrecacheTextureReplacements"},
    {"EmuCore/GS", "VsyncQueueSize"},
    {"EmuCore/GS", "SyncToHostRefreshRate"},
    {"SPU2/Output", "StandardVolume"},
    {"SPU2/Output", "FastForwardVolume"},
    {"SPU2/Output", "BufferMS"},
    {"SPU2/Output", "OutputLatencyMS"},
    {"Framerate", "NominalScalar"},
    {"ARMSX2iOS/FramePacing", "Preset"},
    {"ARMSX2iOS/FramePacing", "TargetFPS"},
    {"Achievements", "Enabled"},
    {"Achievements", "ChallengeMode"},
    {"ARMSX2iOS/UI", "InvertLeftStickX"},
    {"ARMSX2iOS/UI", "InvertLeftStickY"},
    {"ARMSX2iOS/UI", "InvertRightStickX"},
    {"ARMSX2iOS/UI", "InvertRightStickY"},
    {"Pad1", "PressureModifier"},
};

// Settings without a row, or that only go with one. Reset All deletes these too.
static constexpr ARMSX2PerGameINIKey kARMSX2PerGameResetOnlyKeys[] = {
    {"ARMSX2iOS/PerGame", "Enabled"},
    {"ARMSX2iOS/PerGame", "ManualMTVU"},
    {"ARMSX2iOS/PerGame", "ManualMTVUVersion"},
    {"EmuCore/Speedhacks", "vuThread"},
    {"ARMSX2iOS/FramePacing", "DynamicResolution"},
    {"EmuCore", "EnablePatches"},
    {"EmuCore", "AutoTune"},
    // Older builds saved the EE Core choice in these two, which the core never read.
    {"EmuCore/CPU", "CoreType"},
    {"EmuCore/CPU", "UseArm64Dynarec"},
    {"EmuCore/GS", "UserHackOverrides"},
    {"EmuCore/GS", "GSBackThreadMode"},
    {"EmuCore/GS", "HWScaler"},
    {"EmuCore/Speedhacks", "iopThread"},
    {"EmuCore/Speedhacks", "DynamicEECycleRate"},
};

// Older builds stamped deinterlace_mode 7 into every per-game file with overrides on. Nobody
// picked that deliberately, Blend BFF was offered as 6, so drop it and let Automatic apply again.
// Exact 7 only.
void ARMSX2MigratePerGameDeinterlaceBlend(SettingsInterface* si)
{
    // si is Host's base layer, kept for the null check; the flag goes through the locked accessors.
    if (!si || Host::GetBaseBoolSettingValue("ARMSX2iOS/Migrations", "PerGameDeinterlaceBlendV1", false))
        return;

    FileSystem::FindResultsArray files;
    FileSystem::FindFiles(EmuFolders::GameSettings.c_str(), "*.ini",
        FILESYSTEM_FIND_FILES | FILESYSTEM_FIND_HIDDEN_FILES, &files);

    u32 repaired = 0;
    for (const FILESYSTEM_FIND_DATA& fd : files) {
        INISettingsInterface game_si(fd.FileName);
        if (!game_si.Load())
            continue;
        if (!game_si.ContainsValue("EmuCore/GS", "deinterlace_mode") ||
            game_si.GetIntValue("EmuCore/GS", "deinterlace_mode", 0) != 7)
            continue;

        game_si.DeleteValue("EmuCore/GS", "deinterlace_mode");
        game_si.RemoveEmptySections();
        if (game_si.Save())
            repaired++;
    }

    Host::SetBaseBoolSettingValue("ARMSX2iOS/Migrations", "PerGameDeinterlaceBlendV1", true);
    Host::CommitBaseSettingChanges();
    std::fprintf(stderr, "@@IOS_DEINTERLACE_MIGRATION@@ scanned=%zu repaired=%u\n", files.size(), repaired);
    std::fflush(stderr);
}

void ARMSX2ReplacePerGameNullRenderer()
{
    FileSystem::FindResultsArray files;
    FileSystem::FindFiles(EmuFolders::GameSettings.c_str(), "*.ini",
        FILESYSTEM_FIND_FILES | FILESYSTEM_FIND_HIDDEN_FILES, &files);

    for (const FILESYSTEM_FIND_DATA& fd : files) {
        INISettingsInterface si(fd.FileName);
        if (!si.Load() || si.GetIntValue("EmuCore/GS", "Renderer", -1) != static_cast<int>(GSRendererType::Null))
            continue;
        si.SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(GSRendererType::Metal));
        si.Save();
    }
}

static bool ARMSX2HasPerGameSettingKey(const INISettingsInterface& si)
{
    return std::any_of(std::begin(kARMSX2PerGameSettingKeys), std::end(kARMSX2PerGameSettingKeys),
        [&si](const ARMSX2PerGameINIKey& entry) { return si.ContainsValue(entry.section, entry.key); });
}

static void ARMSX2SetPerGameINIValue(INISettingsInterface& si, const char* section, const char* key, id value)
{
    if (value == NSNull.null) {
        si.DeleteValue(section, key);
    } else if ([value isKindOfClass:NSString.class]) {
        si.SetStringValue(section, key, [value UTF8String]);
    } else if (CFGetTypeID((__bridge CFTypeRef)value) == CFBooleanGetTypeID()) {
        si.SetBoolValue(section, key, [value boolValue]);
    } else if (CFNumberIsFloatType((__bridge CFNumberRef)value)) {
        si.SetFloatValue(section, key, [value floatValue]);
    } else {
        int number = [value intValue];
        if (std::string_view(section) == "EmuCore/Speedhacks" && std::string_view(key) == "EECycleRate" &&
            number < 0 && ARMSX2RetroAchievementsHardcoreActive()) {
            ARMSX2LogRetroAchievementsHardcoreBlock("per_game_ee_underclock");
            number = 0;
        }
        si.SetIntValue(section, key, number);
    }
}

static BOOL ARMSX2SavePerGameSettings(INISettingsInterface& si, NSString* isoName)
{
    Error error;
    if (!si.Save(&error)) {
        NSLog(@"[ARMSX2Bridge] Game settings save error: %@", ARMSX2NSStringFromStdString(error.GetDescription()));
        return NO;
    }
    if (isoName.length == 0 || ARMSX2PathIsRunningDisc(ARMSX2ResolveISOPath(isoName)))
        ARMSX2RequestPerGameSettingsReload();
    return YES;
}

@implementation ARMSX2Bridge (GameSettingsSave)

+ (BOOL)applyPerGameChanges:(nonnull NSDictionary<NSString *, id> *)changes forISO:(nullable NSString *)isoName {
    std::string serial;
    u32 crc = 0;
    if (!ARMSX2PerGameIdentityForISO(isoName, &serial, &crc))
        return NO;
    INISettingsInterface si(ARMSX2PerGameSettingsPath(serial, crc));
    if (!ARMSX2LoadPerGameSettingsForWrite(si))
        return NO;

    bool claimsChanged = false;
    for (NSString* name in changes) {
        NSArray<NSString*>* parts = [name componentsSeparatedByString:@"\n"];
        if (parts.count != 2)
            continue;
        const char* section = parts[0].UTF8String;
        const char* key = parts[1].UTF8String;
        ARMSX2SetPerGameINIValue(si, section, key, changes[name]);
        claimsChanged |= PerGameOverrideKeys::ClaimsAGameDBSetting(section, key);
    }
    if (claimsChanged)
        ARMSX2StoreDerivedPerGameHackClaims(si);

    // Nothing reads this any more. Older versions clear the whole game without it.
    if (ARMSX2HasPerGameSettingKey(si))
        si.SetBoolValue("ARMSX2iOS/PerGame", "Enabled", true);
    else
        si.DeleteValue("ARMSX2iOS/PerGame", "Enabled");
    si.RemoveEmptySections();
    return ARMSX2SavePerGameSettings(si, isoName);
}

+ (BOOL)resetGameSettingsForISO:(nullable NSString *)isoName {
    std::string serial;
    u32 crc = 0;
    if (!ARMSX2PerGameIdentityForISO(isoName, &serial, &crc))
        return NO;

    // First, because it puts back what the game had before auto-tune, and that has to go too.
    AutoTune::ResetForGame(serial, crc);

    const std::string path = ARMSX2PerGameSettingsPath(serial, crc);
    if (!FileSystem::FileExists(path.c_str()))
        return YES;
    INISettingsInterface si(path);
    if (!ARMSX2LoadPerGameSettingsForWrite(si))
        return NO;
    for (const ARMSX2PerGameINIKey& entry : kARMSX2PerGameSettingKeys)
        si.DeleteValue(entry.section, entry.key);
    for (const ARMSX2PerGameINIKey& entry : kARMSX2PerGameResetOnlyKeys)
        si.DeleteValue(entry.section, entry.key);
    // Cheats stay as they are, so an On stays. An Off is left over from the old switch.
    if (!si.GetBoolValue("EmuCore", "EnableCheats", true))
        si.DeleteValue("EmuCore", "EnableCheats");
    si.RemoveEmptySections();
    return ARMSX2SavePerGameSettings(si, isoName);
}

+ (BOOL)hasOwnSettingsForSerial:(nullable NSString *)serial crc:(nullable NSString *)crcString {
    unsigned int crc = 0;
    if (crcString.length == 0 || ![[NSScanner scannerWithString:crcString] scanHexInt:&crc] || crc == 0)
        return NO;
    INISettingsInterface si(ARMSX2PerGameSettingsPath(serial.UTF8String ?: "", crc));
    return si.Load() && ARMSX2HasPerGameSettingKey(si);
}

@end
