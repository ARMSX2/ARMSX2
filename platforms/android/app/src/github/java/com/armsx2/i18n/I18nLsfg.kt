package com.armsx2.i18n

/**
 * Frame-generation strings, github flavour only.
 *
 * The play source set has an empty map of the same name, so these are absent from the Play build
 * rather than present-but-unreachable. [EN] merges whichever one is in scope.
 */
internal val LSFG_EN: Map<String, String> = mapOf(
    "perf.lsfg.label" to "Frame Generation (LSFG)",
    "perf.lsfg.description" to "Insert interpolated frames between rendered ones. Needs Vulkan, an Adreno 7xx or newer GPU (or a 6xx running a Turnip driver) or a Mali GPU running malisx2, and your own copy of Lossless Scaling.",
    "perf.lsfg.multiplier.label" to "Generated Frames",
    "perf.lsfg.multiplier.description" to "Frames displayed for each frame the emulator renders. Higher is smoother but adds latency and GPU load.",
    "perf.lsfg.model.label" to "Frame Generation Model",
    "perf.lsfg.model.lsfg31" to "LSFG 3.1",
    "perf.lsfg.model.lsfg4" to "LSFG 4",
    "perf.lsfg.model.description" to "LSFG 4 is Lossless Scaling's newer model. It follows large camera movements better and rebuilds what moving objects uncover more cleanly, with less ghosting and fewer halos. It is heavier at x2: the first generated frame takes about 60% more GPU time than with LSFG 3.1, by Lossless Scaling's figures. Each further frame at x3 and x4 costs less, so the gap narrows as the multiplier goes up. It needs the Lossless.dll from Lossless Scaling 3.3 or later; with an older import, LSFG 3.1 runs instead. Switching takes effect right away.",
    "perf.lsfg.model.unavailable" to "LSFG 4 is not in the imported file. Import Lossless.dll from Lossless Scaling 3.3 or later to use it.",
    "perf.lsfg.performance.label" to "Performance Mode",
    "perf.lsfg.performance.description" to "LSFG 3.1: use the lighter 3.1p interpolation shaders. LSFG 4: track motion at a smaller size, with one motion level fewer. Cheaper on the GPU either way, slightly softer around fast motion. LSFG 3.1 ignores it if your Lossless.dll is too old to include 3.1p.",
    "perf.lsfg.fp16.label" to "Half Precision",
    "perf.lsfg.fp16.description" to "Use the half-precision (fp16) shaders, which phone GPUs often run much faster. Some drivers handle fp16 badly: if generated frames look wrong, turn this off. Turning it on takes effect the next time a game starts, and the performance overlay shows fp16 while it is in use.",
    "perf.lsfg.adaptive.label" to "Adaptive frame pacing",
    "perf.lsfg.adaptive.description" to "Vary how many frames are generated to hold a steady on-screen rate, instead of always multiplying by the same amount. Helps most in games that swing between 60 and 30fps, where a fixed multiplier makes every transition visible. Targets your display\u2019s refresh rate.",
    "perf.lsfg.flowScale.label" to "Motion Detail",
    "perf.lsfg.flowScale.description" to "Resolution of the motion analysis. At Auto it follows the resolution the game renders at, so none of the game's own detail is lost. Lower is much cheaper and blurs fine detail in the generated frames.",
    "perf.lsfg.flowScale.auto" to "Auto",
    "perf.lsfg.dll.label" to "Lossless.dll",
    "perf.lsfg.dll.none" to "Not selected. Tap to choose your Lossless.dll",
    "perf.lsfg.dll.selected" to "Selected. Tap to choose a different file",
    "perf.lsfg.dll.reading" to "Reading shaders\u2026",
    "perf.lsfg.dll.imported" to "Imported: %1\$d shaders, %2\$s. Tap to choose a different file",
    "perf.lsfg.dll.ready" to "Ready: %1\$s. Tap to choose a different file",
    "perf.lsfg.dll.models.both" to "LSFG 3.1 and LSFG 4",
    "perf.lsfg.dll.models.lsfg31" to "LSFG 3.1 only (LSFG 4 needs Lossless Scaling 3.3 or later)",
    "perf.lsfg.dll.importFailed" to "Could not read the selected file.",
    "perf.lsfg.dll.notADll" to "That file is not a readable Lossless.dll.",
    "perf.lsfg.requirements.title" to "Frame Generation requirements",
    "perf.lsfg.requirements.body" to "Frame generation uses Lossless Scaling\u2019s own interpolation shaders. ARMSX2 does not include them: you must own Lossless Scaling and supply its Lossless.dll yourself.\n\nIt also requires the Vulkan renderer and an Adreno 7xx or newer GPU, an Adreno 6xx running a Turnip driver, or a Mali GPU running malisx2. On anything else it stays off.",
    "perf.lsfg.requirements.accept" to "I understand",
    "perf.lsfg.unavailable.notBuilt" to "Frame generation is not included in this build.",
    "perf.lsfg.unavailable.notVulkan" to "Frame generation requires the Vulkan renderer.",
    "perf.lsfg.unavailable.gpu" to "Frame generation requires an Adreno 7xx or newer GPU, an Adreno 6xx running a Turnip driver, or a Mali GPU running malisx2.",
    "perf.lsfg.unavailable.noDll" to "Select your Lossless.dll to enable frame generation.",
    "perf.lsfg.unavailable.badDll" to "The selected file is not a readable Lossless.dll.",
    "perf.lsfg.unavailable.initFailed" to "Frame generation could not start on this device. Check the log for details.",
    "perf.lsfg.unavailable.deviceLost" to "Frame generation made the GPU fail on this device, so it has been turned off. To try it again, switch it off and on. A GPU driver update also tries it again.",
)
