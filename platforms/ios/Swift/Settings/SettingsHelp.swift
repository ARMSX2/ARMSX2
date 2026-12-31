// SettingsHelp.swift — what the info button says, by row title, in Settings and in one game's panel
// SPDX-License-Identifier: GPL-3.0+

/// A row that passes its own `info:` keeps it. Keyed by the English title, so a title used
/// twice for different things must pass its text at the row instead.
enum SettingsHelp {
    static func info(_ title: String) -> String? { texts[title] ?? buildTexts[title] }

    // The texts that differ in the App Store build, which never has JIT.
#if ARMSX2_APP_STORE
    private static let buildTexts: [String: String] = [
        "Automatic Load Last Game": "Skips the app intro and menu and starts the last game you played.",
    ]
#else
    private static let buildTexts: [String: String] = [
        "Automatic Load Last Game": "Skips the app intro and menu and starts the last game you played, after the JIT check.",
        "Auto-open StikDebug/StosDebug": "Opens StikDebug or StosDebug for you when a game needs JIT and it is off. It waits a while before trying again.",
        "EE Core": "The PS2's main CPU. JIT translates its code ahead and is far faster. Interpreter runs one instruction at a time and is only for finding a bug.",
        "IOP": "The PS2's input and output CPU, for discs, controllers and memory cards. JIT is far faster than Interpreter.",
        "VU0": "Vector unit 0, used for game maths and physics. JIT is far faster than Interpreter.",
        "VU1": "Vector unit 1, which prepares the 3D graphics. JIT is far faster. Interpreter here alone fixes some games that crash or look wrong.",
    ]
#endif

    private static let roundMode = "How this unit rounds the results of its maths. The default suits nearly all games. Change it only for a game with a known problem, or games can crash."
    private static let clampMode = "How numbers too large for normal maths are handled. Normal suits nearly all games. Stronger modes fix some games but are slower."
    private static let skipdraw = "Skips drawing a range of surfaces, from Start to End. Removes a broken effect, such as a blur or ghost image, along with the effect itself. 0 turns it off."
    private static let createCard = "Makes a card with this name. It appears under Available Cards; pick it in a slot above to use it."

    private static let texts: [String: String] = [
        // Graphics
        "Internal Resolution": "Lower values can help heavy games. Higher values look better but cost a lot of speed. Applies at once; the picture may stutter for a moment.",
        "Spatial Upscaler": "MetalFX enlarges the picture for your screen. That is extra work and can make your device warmer.",
        "MetalFX Quality": "How large a picture MetalFX makes. Sharpest fills every pixel of your screen. Balanced and Coolest make a smaller picture, which is less work.",
        "TV/CRT Shader": "Scanline and CRT effects are subtle on high-resolution displays and are more visible at a lower Internal Resolution.",
        "Aspect Ratio": "The shape of the picture. Auto uses what the game asks for. 16:9 stretches a 4:3 game unless it has a widescreen patch.",
        "Custom Ratio": "Width divided by height, used when Aspect Ratio or FMV Aspect Ratio is Custom. 1.78 is 16:9, 2.22 is 20:9.",
        "FMV Aspect Ratio": "A separate shape used only while a movie plays, for games whose movies are 4:3 in a widescreen game. Off keeps the Aspect Ratio above.",
        "Custom Scale": "Any size between 25% and 800% of the PS2's own, for a device that runs one between the steps of the menu. 100% is native.",
        "Shader Resolution": "Runs the shader effects on a smaller picture and stretches the result. Lower is faster and a little softer.",
        "Display Filtering": "How the finished picture is smoothed when it is scaled to your screen. Off keeps hard pixels, Sharp keeps them crisper than Smooth.",
        "Vertical Stretch": "Stretches the picture up and down. Useful with Integer Scaling, to fill the height it leaves empty. 100% is no stretch.",
        "Crop Left": "Trims this many PS2 pixels off the left edge, where some games leave a black or broken band a TV would hide.",
        "Crop Top": "Trims this many PS2 pixels off the top edge, where some games leave a black or broken band a TV would hide.",
        "Crop Right": "Trims this many PS2 pixels off the right edge, where some games leave a black or broken band a TV would hide.",
        "Crop Bottom": "Trims this many PS2 pixels off the bottom edge, where some games leave a black or broken band a TV would hide.",
        "Auto Progressive Scan": "Holds Triangle and Cross while a game starts, which some games ask for before they offer a sharper 480p picture. Other games ignore it. Not used when a save state loads.",
        "Side-by-Side VR": "Draws the game twice, side by side, for a phone VR headset. Size, Distance and Height move the two pictures.",
        "VR Size": "How large each of the two pictures is.",
        "VR Distance": "Moves the two pictures apart or together, to match your eyes and the headset.",
        "VR Height": "Moves both pictures up or down.",
        "Software Threads": "Extra threads the Software renderer draws with. More is faster on devices with many cores.",
        "Thread Tile Height": "How tall a strip each Software renderer thread draws. Leave it at 4 unless you are testing.",
        "Software Auto Flush": "Lets the Software renderer finish drawing before a game reads the picture back. Leave it on: off is faster but breaks some effects.",
        "Texture Upscaling": "Makes sharper copies of game textures on the CPU while you play, the way a texture pack does. Uses more memory and battery. 4x is for powerful devices.",
        "Auto Flush": "Draws sooner when a game uses what it has just drawn, which fixes missing effects and sprites in some games. Slower. Sprites Only costs less.",
        "Disable Vertex Shader Expand": "Draws sprites and lines without the GPU shortcut. Only for testing a graphics problem.",
        "Disable Framebuffer Fetch": "Stops the renderer reading the picture back in its shaders. Only for testing a graphics problem; it is usually slower.",
        "Spin CPU During Readbacks": "Keeps the CPU busy while it waits for the GPU, which can shorten the wait. Uses more power. For testing.",
        "Spin GPU During Readbacks": "Keeps the GPU busy while the CPU reads the picture back, which can shorten the wait. Uses more power. For testing.",
        "Disable Safe Features": "Turns off accuracy work the renderer always does. Faster in rare cases, but games can look broken.",
        "Disable Render Fixes": "Turns off the renderer's built-in fixes for particular effects. For testing whether one of them causes a problem.",
        "Texture Filtering": "How textures are smoothed. Nearest keeps hard pixels. The PS2 default smooths what the game asks for. Forced smooths everything, which can blur text and 2D art.",
        "FXAA": "Smooths jagged edges after the picture is drawn. Costs little, but text and fine detail get a bit softer.",
        "Shade Boost": "Lets you change brightness, contrast, colour and gamma below. Costs almost no speed.",
        "Brightness": "Makes the whole picture lighter or darker. 50 leaves it as the game made it.",
        "Contrast": "The difference between light and dark parts. 50 leaves it as the game made it.",
        "Saturation": "How strong the colours are. 50 leaves it as the game made it.",
        "Gamma": "Lightens or darkens the mid-tones, which makes dark scenes easier to see. 50 leaves it as the game made it.",
        "CAS Sharpening": "AMD FidelityFX sharpening. It brings back detail that upscaling softens, for a little GPU time.",
        "CAS Sharpness": "How strong the sharpening is. Too high shows bright halos around edges.",
        "Renderer": "Metal uses the GPU and suits nearly every game. Software draws on the CPU: much slower, but more exact, so try it when a game draws something wrong.",
        "Blending Accuracy": "How exactly the PS2's colour blending is copied. Basic suits most games. Raise it if fog, glass or shadows look wrong. Each step costs GPU time.",
        "Dithering": "The PS2 adds a fine dot pattern to hide colour bands. Scaled makes the dots grow with Internal Resolution, Unscaled keeps them small, Off removes them.",
        "Hardware Mipmapping": "Uses smaller copies of a texture for things far away, as the PS2 does. Turning it off can fix shimmer or stripes in a few games.",
        "Max Anisotropy": "Keeps floors and roads sharp when seen at a low angle. Costs a little GPU time and causes glitches in a few games.",
        "Deinterlace": "Many PS2 games draw every other line in turn. Automatic picks a mode for each game. Try another mode if the picture shakes, flickers or shows comb lines.",
        "Screen Offsets": "Places the picture where the game asks, as a TV would. Some games then move or get black bars.",
        "Show Overscan": "Shows the edges a TV would cut off. Only matters for games that draw past the safe area.",
        "Anti-Blur": "Undoes the blur some games add on purpose. Less exact than a PS2, but sharper in many games.",
        "Disable Interlace Offset": "Stops the half-line shift between frames. Can make some games less blurry.",
        "Skip Duplicate Frames": "In 25 and 30 fps games, a frame that repeats the last one is not shown twice. This gives the GPU more time when it is near its limit, but frame pacing gets less even and input can lag a little.",
        "Integer Scaling": "Scales the picture only by whole numbers, so every PS2 pixel is the same size. Leaves larger black borders.",

        // Hardware Fixes
        "AA1": "The PS2's own edge smoothing. A few games need it to look right, but it can make games much slower.",
        "Accurate Alpha Test": "Draws see-through parts such as leaves, fences and decals exactly as the PS2 does. Fixes missing shadows or decals in some games, for some GPU time.",
        "CPU Sprite Render BW": "The widest picture the CPU Sprite Renderer works on. 0 turns it off. For games with broken sprites or text.",
        "CPU Sprite Render Level": "Which shapes the CPU Sprite Renderer takes over. Only matters when CPU Sprite Render BW is above 0.",
        "Hardware Download Mode": "How pictures are read back from the GPU when a game asks for them. Enabled is exact. The other modes skip readbacks: faster, but effects can break. Set it back first if a game looks wrong.",
        "Texture Inside RT": "Lets a game use part of an earlier frame as a texture. Fixes missing effects in some games.",
        "Limit 24-Bit Depth": "Cuts depth values to 24 bits. Helps games where surfaces flicker through each other.",
        "Native Scaling": "Copies how the PS2 scales 2D effects, which reduces seams and lines when upscaling.",
        "CPU CLUT Render": "Finds when a game draws its own colour palette and renders that on the CPU instead of the GPU.",
        "GPU Target CLUT": "Finds when a game draws its own colour palette and renders that on the GPU with special care.",
        "Bilinear Upscale": "Smooths textures that the game expects to be filtered when upscaling, such as the sun glare in Brave.",
        "GPU Palette Conversion": "The GPU converts palette textures instead of the CPU. Faster in some games, slower in others.",
        "CPU Framebuffer Conversion": "Converts 4-bit and 8-bit frames on the CPU. Fixes Harry Potter and Stuntman games, but costs a lot of speed.",
        "Read Targets When Closing": "Writes the GPU's frames back to PS2 memory when the game closes. Can prevent missing graphics after a save state, but can also damage them.",
        "Disable Depth Emulation": "Turns off depth buffers in the texture cache. Causes glitches; only for testing.",
        "Disable Partial Invalidation": "Drops a whole texture when part of it changes. Lighter on the CPU. Helps games on the Snowblind engine.",
        "Preload Frame Data": "Uploads PS2 memory to the GPU at the start of each frame. A few effects need it to look right.",
        "Estimate Texture Region": "Guesses a smaller texture size when the game does not set one. Helps games on the Snowblind engine.",
        "Draw Buffering": "Merges draws in games that switch blending often, so the GPU gets fewer of them.",
        "Unscaled Palette Draw": "Draws palette textures at the PS2's own resolution.",
        "Use the game database value": "Drops your value for this setting, so the game database chooses again for each game.",

        // Upscaling Hacks
        "Trilinear Filtering": "Blends between texture sizes, so surfaces at a steep angle blur less. PS2 uses it where the game asks, Forced everywhere. Needs Hardware Mipmapping.",
        "Half-pixel Offset": "Moves the picture by half a pixel. Can fix blurry or shifted fog, bloom and glow when upscaling. Try the modes one by one.",
        "Round Sprite": "Fixes lines through 2D sprites when upscaling. Half is for flat sprites, Full for all.",
        "Align Sprite": "Fixes vertical lines in some games when upscaling.",
        "Merge Sprite": "Draws many small post-processing sprites as one, which removes lines when upscaling.",
        "Wild Arms Offset": "Lowers the GS precision to close gaps between pixels when upscaling. Fixes the text in Wild Arms games.",
        "Texture Offset X": "Moves textures sideways by this much. For lines or doubled edges in some games; the game database often sets it.",
        "Texture Offset Y": "Moves textures up or down by this much. For lines or doubled edges in some games; the game database often sets it.",
        "Skipdraw Start": skipdraw,
        "Skipdraw End": skipdraw,

        // CPU and Speedhacks
        "EE FPU Round Mode": roundMode,
        "VU0 Round Mode": roundMode,
        "VU1 Round Mode": roundMode,
        "EE Clamp Mode": clampMode,
        "VU Clamp Mode": clampMode,
        "EE Cycle Rate": "How much power the PS2's main CPU gets. -1 is about 75%, -2 about 60%, -3 about 50%.\nBelow 0, your device has less to do. A game with power to spare can run faster. A game that needs it all gets choppy or slows down, even when the speed shows 100%. Sound or timing can also go wrong, mostly at -2 and -3.\nAbove 0 can fix slowdown inside a game, but costs speed.\nPicture quality and saves stay the same.",
        "EE Cycle Skip": "Skips main CPU work. Faster in some games, but it can break their timing, and each step is riskier.",
        "GS Multi-threading": "Draws on a second CPU thread. Can be faster on iPads with M chips, slower on iPhones. Auto keeps it off.",
        "VU1 Thread": "Auto lets the emulator choose for each game. On and Off always apply.",
        "Fast VU1 Math": "Without JIT, VU1 normally does its math exactly as a PS2 does. This uses the phone's own float math instead, as the JIT does. Game logic stays exact, but some models or effects can look slightly off.",
        "Fast Boot": "Starts the game at once and skips the PS2 logo. A few games only work with it off.",

        // Game Fixes
        "GameDB PNACH Patches": "Applies the compatibility patches the game database has for games known to need them. Leave it on.",
        "GameDB Core Fixes": "Turns on the fixes the game database lists for each game. Many games need them, and the Manual Fixes below need this on.",
        "GameDB Graphics Fixes": "Turning this off drops all automatic graphics fixes. To change one value, use Upscaling Hacks or Hardware Fixes instead: the rest stays automatic. Only Skipdraw needs this off.",
        "VU Add-Sub Hack": "For Tri-Ace games: Star Ocean 3, Radiata Stories and Valkyrie Profile 2.",
        "Extra XGKICK Hack": "Exact timing for the VU's XGKICK. Slower.",
        "EE Timing Hack": "A general timing fix. Known to help Digital Devil Saga and SSX.",
        "Instant DMA Hack": "For cache problems. Known to help Fire Pro Wrestling Z.",
        "Software Renderer FMV Hack": "Uses the Software renderer while videos play. Some games with complex videos need it.",
        "Skip MPEG Hack": "Skips videos, so a game that hangs on one can go on.",
        "OPH Flag Hack": "Known to help Bleach Blade Battlers, Growlanser II and III, and Wizardry.",
        "DMA Busy Hack": "Known to help Mana Khemia 1, Metal Saga and Pilot Down Behind Enemy Lines.",
        "VIF1 Stall Hack": "Delays VIF1 stalls. For the SOCOM 2 HUD and a loading hang in Spy Hunter.",
        "GIF FIFO Hack": "Emulates the GIF FIFO. Exact but slower. Known to help FIFA Street 2.",
        "Goemon TLB Hack": "Preloads the TLB, which stops TLB misses in Goemon.",
        "I-Bit Hack": "Stops constant recompiling in some games. Known to help Scarface The World is Yours and Crash Tag Team Racing.",
        "VU Sync Hack": "Runs the vector units a step behind, which fixes timing problems in a few games.",
        "VU Overflow Hack": "Checks for numbers that overflow. For Superman Returns.",
        "Blit Internal FPS Hack": "Another way to measure a game's own frame rate, for games where the FPS reading is wrong.",
        "Full VU0 Sync Hack": "Syncs VU0 on every COP2 instruction. Tighter timing, but slower.",

        "Widescreen Patches": "Makes games that support it fill a wide screen. Set Aspect Ratio to 16:9 as well.",
        "No-Interlacing Patches": "Removes flicker and combing lines in games that have a patch for it.",

        // Frame Pacing and Audio
        "Frame Limiter": "Keeps games at their normal speed. Off, games run as fast as your device can, which uses more battery.",
        "FPS Target": "Changes how often the picture updates. The game keeps its normal speed.",
        "Queue Size": "How many finished frames can wait to be shown. Lower makes controls feel quicker, higher hides stutter.",
        "Sync to Host Refresh": "Runs the game at your screen's refresh rate when the two are close, for smoother motion. The game speed changes very slightly.",
        "Buffer Size": "How much sound is kept ready, in milliseconds. Raise it if the sound crackles; lower keeps sound closer to the picture.",
        "Output Latency": "How long iOS holds sound before it plays. Lower reacts faster, higher crackles less.",
        "Emulator Volume": "Controls emulator and game audio only. iOS system volume and other apps stay separate.",
        "Fast-Forward Volume": "The game's volume while fast-forwarding.",

        // Textures
        "Load Replacement Textures": "Loads PNG or DDS texture packs from Documents/textures/[Game Serial]/replacements/. Texture packs use app storage and may be large.",
        "Async Loading": "Loads replacement textures in the background to reduce boot stalls.",
        "Precache Textures": "Loads all replacements when the game starts. Faster in-game, but uses more RAM.",

        // RetroAchievements
        "Hardcore Mode": "Hardcore blocks cheat engines, PNACH cheat imports, slowdown, frame advance, and save-state loading. Turning Hardcore on during a running game applies after a full reset.",
        "Achievement Notifications": "Shows a pop-up when you unlock an achievement.",
        "Leaderboard Notifications": "Shows a pop-up when a leaderboard try starts, fails or is sent.",
        "In-Game Overlays": "Shows challenge and progress icons on screen while you play.",
        "Log Out": "Signs out of RetroAchievements on this device. Achievements you unlocked stay on your account.",
        "Log In": "Signs in with your RetroAchievements account, so games can unlock achievements.",
        "Log In Again": "Your sign-in ran out or failed. Sign in again to keep unlocking achievements.",

        // Emulation-Only Mode
        "Emulation-Only Mode Timer": "How long to wait before unloading. It counts from the moment the game, its patches and its textures have loaded.",
        "Disable Quick Menu": "Unloads the pause menu after the timer, which frees memory. You can no longer open it in that game.",
        "Disable Virtual Control Layout": "Unloads the on-screen buttons after the timer. Only with a controller connected; without one they stay.",
        "Disable Cheats, Widescreen and Dynamic Patches": "Unloads cheats and patches after the timer, which frees memory.",
        "Disable RetroAchievements": "Stops RetroAchievements after the timer. Nothing unlocks for the rest of that game.",
        "Disable OSD and Performance Overlays": "Unloads on-screen messages and the performance overlay after the timer.",
        "Disable Frame Pacing": "Stops the frame-time monitor after the timer. The frame limiter and sound timing keep working.",
        "Disable PINE Server": "Stops PINE, which lets other apps read and change game memory, as some trackers do.",
        "Disable PCSX2 Input Recording": "Unloads input recording, which records and replays controller input.",
        "Clear Network Cache": "Empties the app's download cache, such as covers, when unloading.",

        // Save States
        "Save every": "How often the auto-save slot is written while you play.",
        "Save when leaving the game": "Writes the auto-save slot when you leave the game.",
        "Save when battery is low": "Saves at once at 5% battery, then every minute until you charge.",
        "Undo lasts": "How long the Undo button stays after you load, overwrite or delete a save state.",

        // Memory Cards
        "Slot 1": "The card in the first memory card slot. Most games save here.",
        "Slot 2": "The card in the second slot. Most games only use slot 1; some let you pick a slot or copy saves between them.",
        "Create Card": createCard,
        "Create Folder Card": createCard,

        // Network
        "Use Default HDD Image": "Sets the image back to DEV9hdd.raw in app storage.",
        "Adapter": "The network connection the PS2 uses. Auto picks one for you.",
        "Log DHCP": "Writes the PS2's address requests to the log. For fixing connection problems.",
        "Log DNS": "Writes the PS2's name lookups to the log. For fixing connection problems.",
        "Add Host": "Sends a name the game looks up to an address you choose. Some private servers ask for this.",
        "DNS1": "Auto uses the network's DNS server. Manual uses the address below. Internal answers from the host list and asks the network for the rest.",
        "DNS2": "The server used when DNS1 does not answer. Auto, Manual and Internal work as for DNS1.",

        // Overlay
        "Show FPS": "Frames the game draws each second.",
        "Show VPS": "Screen refreshes the PS2 sends each second, usually 60 or 50, even when the game draws fewer frames.",
        "Show Speed": "Emulation speed as a percentage. 100% is full speed.",
        "Show CPU": "How busy each emulator thread keeps your device's CPU.",
        "Show GPU": "How busy your device's GPU is.",
        "Show Resolution": "The resolution the game is drawn at.",
        "Show GS Stats": "Draw calls and other numbers from the PS2's graphics chip. For finding slow scenes.",
        "Show Indicators": "Icons for pause, fast-forward and slow motion.",
        "Show Settings": "Lists the settings that change accuracy or speed, in the bottom right corner.",
        "Show Inputs": "Shows which buttons are pressed, in the bottom left corner.",
        "Show Frame Times": "A graph of how long each frame took. Spikes are stutters.",
        "Show Version": "The ARMSX2 version, handy on screenshots for a bug report.",
        "Show Hardware Info": "Your device's CPU and GPU.",
        "Show Texture Replacements": "How many textures were dumped and replaced, in the top right corner.",

        // Presets, Storage, Menu Sounds
        "Scan Selected Folder": "Looks through the folder again and imports anything new. Existing files are not overwritten.",
        "Remove Folder Access": "ARMSX2 forgets the folder. Nothing in it is deleted.",
        "Refresh Storage Usage": "Measures the sizes above again.",
        "Add External Game Folder": "Adds a folder on a USB drive, SSD or other Files location. Its games appear in the library and play from there, without a copy.",
        "Clear Texture Dumps": "Deletes textures dumped for making texture packs, and turns dumping off. Replacement packs are kept.",
        "Clear Diagnostic Logs": "Deletes the logs of past launches and old report ZIPs. The running launch keeps its log.",
        "Clear All Generated Files": "Deletes the cache, temporary files, save-state safety backups, texture dumps and logs. Games, saves, memory cards, covers, settings and texture packs are kept.",
        "Menu Sound Volume": "How loud the menu sounds are. Game sound has its own volume under Audio.",
        "Dump Mipmaps": "Also dumps the smaller copies of a texture that games use for things far away. Most packs do without them.",
        "Dump During FMV": "Also dumps textures while a video plays. Videos make many textures nobody replaces, so leave it off unless you need them.",
        "Dump Direct Textures": "Dumps textures that store their colours directly, at 16, 24 or 32 bits. Most of a game's textures are like this.",
        "Dump Palette Textures": "Dumps textures that take their colours from a palette, at 4 or 8 bits. Many fonts and menus are like this.",
        "Preview Changes In-Game": "When you change a setting, the panel hides and the running game shows the result. The game then goes back to the same moment, and no save slot is used.",
        "Press Circle to Stop Live Preview": "Only Circle or a tap ends the preview, so Left and Right keep changing the setting while you watch. Off, any button ends it.",

        "Invert Left Horizontal": "Pushing the left stick left moves right in the game, and right moves left. Applies to the on-screen and connected controllers.",
        "Invert Left Vertical": "Pushing the left stick up moves down in the game, and down moves up. Applies to the on-screen and connected controllers.",
        "Invert Right Horizontal": "Pushing the right stick left turns right in the game, and right turns left. Applies to the on-screen and connected controllers.",
        "Invert Right Vertical (Camera)": "Pushing the right stick up looks down, and down looks up, as in flight controls. Applies to the on-screen and connected controllers.",
        "Frame Skip": "Shows only some frames to save power on a struggling device. The game itself still runs every frame, so it stays at full speed but looks less smooth.",
        "Lightweight Audio": "Skips the reverb and echo effects, which saves CPU on slower devices. Most games sound a little drier.",
        "NEON Reverb": "Works out reverb with the CPU's vector instructions, which is faster. Restart the game to apply.",
        "Overlay Size": "How large the performance overlay and on-screen messages are.",
        "Overlay Colour": "The colour of the performance overlay text.",
        "Achievement Popup Time": "How long an achievement popup stays on screen.",
        "Leaderboard Popup Time": "How long a leaderboard popup stays on screen.",
        "Dynamic Pacing": "Lets this game draw fewer frames when it falls behind, so it keeps its speed. The game database turns it on for some games.",
        "Fast Forward Speed": "How fast the game runs while fast forward is on. 200% is twice normal speed, if the device keeps up.",
        "Sensitivity While on Aim Mode": "Gives swipes their own sensitivity while you aim. Off uses Swipe Sensitivity.",
        "Sensitivity While Not Aiming": "Gives swipes their own sensitivity while you are not aiming. Off uses Swipe Sensitivity.",
        "Pressure Modifier Strength": "How hard a button counts as pressed while the pressure modifier is held. Some games use light presses, for example to walk instead of run.",
    ]
}
