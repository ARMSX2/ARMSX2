// SettingsOptions.swift — option lists shared by the global settings screens and the per-game tabs.
// SPDX-License-Identifier: GPL-3.0+

import UIKit

/// One list per setting, so a global screen and its per-game tab cannot say different things.
/// UpscaleOptions did this for internal resolution after its two copies drifted; these are the rest.
///
/// Ids are the values the core stores. Titles use the global screen's wording, which is what the
/// translation tables already carry.
enum SettingsOptions {
    /// Prefix for a per-game picker: -1 means inherit rather than override.
    static let useGlobalID = -1

    static func withUseGlobal(_ options: [(id: Int, title: String)],
                              title: String = "Use Global") -> [(id: Int, title: String)] {
        [(id: useGlobalID, title: title)] + options
    }

    // Tags are GSInterlaceMode (pcsx2/Config.h). Automatic lets the game's own GameDB deinterlace
    // fix apply; anything else suppresses it.
    static let deinterlace: [(id: Int, title: String)] = [
        (0, "Automatic (Default)"), (1, "Off (No Deinterlacing)"),
        (2, "Weave (TFF)"), (3, "Weave (BFF)"),
        (4, "Bob (TFF)"), (5, "Bob (BFF)"),
        (6, "Blend (TFF)"), (7, "Blend (BFF)"),
        (8, "Adaptive (TFF)"), (9, "Adaptive (BFF)")
    ]

    // Tags are ThreadSetting (pcsx2/Config.h), for the VU1 thread and GS multi-threading. Auto leaves
    // the thread to the core; On and Off force it.
    static let threadChoice: [(id: Int, title: String)] = [
        (0, "Auto"), (1, "On"), (2, "Off")
    ]

    static let tvShader: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Scanline Filter"), (2, "Diagonal Filter"), (3, "Triangular Filter"),
        (4, "Wave Filter"), (5, "Lottes CRT"), (6, "4xRGSS"), (7, "NxAGSS")
    ]

    // Catalyst does not ship these, and both screens have to hide them together or the per-game
    // tab offers a renderer the global one denies.
    static let renderer: [(id: Int, title: String)] = {
        var options: [(id: Int, title: String)] = [(17, "Metal (Hardware)")]
#if !targetEnvironment(macCatalyst)
        options.append((13, "Software"))
#endif
        return options
    }()

    static let upscaler: [(id: Int, title: String)] = [
        (0, "Off (Bilinear)"), (1, "MetalFX Spatial")
    ]

    static let metalFXQuality: [(id: Int, title: String)] = [
        (0, "Sharpest"), (1, "Balanced"), (2, "Coolest")
    ]

    static let metalFXNoEffect = "At this Internal Resolution, MetalFX may have no effect at this quality."

    /// Whether a usual 640x448 game is still smaller than the picture MetalFX would make of it, at 4:3
    /// in landscape. The shares are those of GSDevice::MetalFXUpscale.
    @MainActor
    static func metalFXHasEffect(resolution: Float, quality: Int) -> Bool {
        let screen = UIApplication.shared.appScreen.nativeBounds.size
        let share: CGFloat = quality == 0 ? 1 : quality == 2 ? 0.7 : 0.85
        let height = min(screen.width, screen.height) * share
        return 448 * CGFloat(resolution) < height && 640 * CGFloat(resolution) < height * 4 / 3
    }

    static let aspectRatio: [(id: Int, title: String)] = [
        (1, "Auto 4:3 / 3:2 (Default)"), (2, "4:3"), (3, "16:9 (Widescreen)"), (4, "10:7"),
        (5, "21:9"), (6, "20:9"), (7, "19.5:9"), (8, "Custom"),
        (0, "Stretch to Window")
    ]

    // Names, not numbers: the core stores FMVAspectRatioSwitch as one of these strings.
    static let fmvAspectRatio: [(id: String, title: String)] = [
        ("Off", "Off (Default)"), ("Auto 4:3/3:2", "Auto 4:3/3:2"), ("4:3", "4:3"),
        ("16:9", "16:9 (Widescreen)"), ("10:7", "10:7"), ("21:9", "21:9"), ("20:9", "20:9"),
        ("19.5:9", "19.5:9"), ("Custom", "Custom")
    ]

    // Tags are GSPostBilinearMode (pcsx2/Config.h).
    static let displayFiltering: [(id: Int, title: String)] = [
        (0, "Off (Pixelated)"), (1, "Smooth (Default)"), (2, "Sharp")
    ]

    // Tags are GSTextureUpscaleMode (pcsx2/Config.h).
    static let textureUpscale: [(id: Int, title: String)] = [
        (0, "Off"), (1, "2x"), (2, "4x")
    ]

    // Tags are GSHWAutoFlushLevel (pcsx2/Config.h).
    static let autoFlush: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Sprites Only"), (2, "Enabled")
    ]

    static let frameSkip: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Show 1 of 2"), (2, "Show 1 of 3"), (3, "Show 1 of 4"), (4, "Show 1 of 5"),
        (5, "Show 1 of 6")
    ]

    // EE cycles. The last is one NTSC frame, IopThread::kDefaultSettingLag; the rest are Android's choices.
    static let iopThreadLag: [(id: Int, title: String)] = [
        (4096, "4096"), (6144, "6144"), (12288, "12288"), (24576, "24576"), (4_915_200, "One Frame (Default)")
    ]

    // RGB as the core's OsdColor; 0 means unset, which draws white.
    static let osdColor: [(id: Int, title: String)] = [
        (0x000000, "White (Default)"), (0x66FF66, "Green"), (0x66E0FF, "Cyan"), (0xFFE066, "Yellow"),
        (0xFFA64D, "Orange"), (0xFF6666, "Red"), (0xFF7AC8, "Pink"), (0xC08CFF, "Purple")
    ]

    static let shaderChainScale: [(id: Int, title: String)] = [
        (100, "100% (Default)"), (75, "75%"), (67, "67%"), (50, "50%")
    ]

    static let textureFiltering: [(id: Int, title: String)] = [
        (0, "Nearest (Pixelated)"), (1, "Bilinear (Forced)"), (2, "Bilinear (PS2 Default)"),
        (3, "Bilinear (Forced excl. Sprite)")
    ]

    static let blendingAccuracy: [(id: Int, title: String)] = [
        (0, "Minimum (Fast)"), (1, "Basic (Default)"), (2, "Medium"), (3, "High"),
        (4, "Full (Slow)"), (5, "Ultra (Very Slow)")
    ]

    static let dithering: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Unscaled"), (2, "Scaled (Default)")
    ]

    static let limit24BitDepth: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Prioritise Upper Bits"), (2, "Prioritise Lower Bits")
    ]

    static let nativeScaling: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Normal"), (2, "Aggressive"), (3, "Normal (Maintain Upscale)"),
        (4, "Aggressive (Maintain Upscale)")
    ]

    static let bilinearUpscale: [(id: Int, title: String)] = [
        (0, "Automatic"), (1, "Force Bilinear"), (2, "Force Nearest")
    ]

    static let maxAnisotropy: [(id: Int, title: String)] = [
        (0, "Off"), (2, "2x"), (4, "4x"), (8, "8x"), (16, "16x")
    ]

    static let hardwareDownloadMode: [(id: Int, title: String)] = [
        (0, "Enabled"), (1, "Force Full"), (2, "No Readbacks"),
        (3, "Unsynchronized"), (4, "Disabled")
    ]

    static let cpuClutRender: [(id: Int, title: String)] = [
        (0, "Disabled"), (1, "Normal"), (2, "Aggressive")
    ]

    static let gpuTargetClut: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Enabled (Exact Match)"), (2, "Enabled (Inside Target)")
    ]

    static let textureInsideRT: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Inside Targets"), (2, "Merge Targets")
    ]

    // Wording from pcsx2-qt, which is where the compatibility advice people follow is written.
    static let cpuSpriteRenderLevel: [(id: Int, title: String)] = [
        (0, "Sprites Only"), (1, "Sprites/Triangles"), (2, "Blended Sprites/Triangles")
    ]

    // -1 is a real TriFiltering value (Automatic), which is why the per-game "use global" marker for
    // this one has to be Int32.min rather than the usual -1.
    static let trilinearFiltering: [(id: Int, title: String)] = [
        (-1, "Automatic / Default"), (0, "Off"), (1, "PS2"), (2, "Forced")
    ]

    static let halfPixelOffset: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Normal / Vertex"), (2, "Special / Texture"),
        (3, "Special / Texture Aggressive"), (4, "Align to Native"),
        (5, "Align to Native + Texture Offset")
    ]

    static let roundSprite: [(id: Int, title: String)] = [
        (0, "Off"), (1, "Half"), (2, "Full")
    ]
}
