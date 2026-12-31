@file:Suppress("UnstableApiUsage", "DEPRECATION")
import org.gradle.api.GradleException
import org.gradle.process.ExecOperations
import javax.inject.Inject
import java.util.Properties

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.compose.compiler)
}

val armsx2Pgo = providers.gradleProperty("armsx2.pgo").orElse("none") // none | generate | optimize
val armsx2PgoProfile = providers.gradleProperty("armsx2.pgoProfile").orElse("") // abs path to merged .profdata (optimize)
// --- build target (baseline vs v8.2) -------------------------------------------------------
// Two artifacts ship per release. The defaults here ARE the baseline build, so an unqualified
// gradle invocation keeps producing exactly what it always did; the v8.2 target sets all three.
//
// armsx2.march is appended to CMAKE_C/CXX_FLAGS rather than set in CMake, because
// BuildParameters.cmake only applies its own -march=armv8-a default when CMAKE_CXX_FLAGS does
// not already carry one — that escape hatch (added after a casal SIGILL on a real Cortex-A53) is
// exactly the seam this needs, and add_compile_options would land after these flags and win.
val armsx2MinSdk = providers.gradleProperty("armsx2.minSdk").orElse("26")
// Pinned, not left to AGP's default: the two targets must differ ONLY where we say they do, and
// an NDK that drifts under one of them makes an A/B meaningless. 29 is what the release targets
// and pgo/armsx2.profdata use.
val armsx2NdkVersion = providers.gradleProperty("armsx2.ndkVersion").orElse("29.0.14206865")
// Empty = let BuildParameters.cmake choose (armv8-a). The v8.2 targets pass an explicit
// -march; FEAT_FP16 and FEAT_DotProd are OPTIONAL at v8.2, so they must be named, not implied.
val armsx2March = providers.gradleProperty("armsx2.march").orElse("")
// Extra CPU flags that must ride alongside -march, verbatim.
//
// This exists for exactly one case that -march alone cannot express: the legacy target builds
// -march=armv8-a so Cortex-A53/A72/A73 can run it, and at that baseline clang emits LL/SC
// (ldxr/stxr) atomics for everything — correct everywhere, but slower on every modern core.
// -moutline-atomics restores LSE on cores that have it via a runtime HWCAP dispatch, so one
// binary is safe on an A53 and still fast on an A78. Passing it through -march would be wrong:
// BuildParameters.cmake's escape hatch tests CMAKE_CXX_FLAGS for "-march=", and the flag has to
// be a separate token on the command line regardless.
val armsx2MarchExtra = providers.gradleProperty("armsx2.marchExtra").orElse("")
// DIAGNOSTIC ONLY (-Parmsx2.recTestHooks=true): compiles the EERecFallback opcode-group
// interpreter bisect into the EE recompiler. Never set for a shipped build.
val armsx2RecTestHooks = providers.gradleProperty("armsx2.recTestHooks").orElse("false")
val armsx2PineDebugger = providers.gradleProperty("armsx2.pineDebugger").map { it.toBooleanStrict() }
val armsx2ApplicationId = providers.gradleProperty("armsx2.applicationId").orElse("com.armsx2")
// Distribution channel, baked into BuildConfig so the app knows which release stream it belongs to
// without guessing from the version string. "nightly" builds ship a distinct applicationId and
// label (see ci-nightly.sh) so they install alongside the stable app instead of replacing
// it; the updater reads CHANNEL to decide whether to follow nightly or stable releases.
val armsx2Channel = providers.gradleProperty("armsx2.channel").orElse("stable")
// The commit this APK is built from, baked into BuildConfig.GIT_COMMIT so a problem report can name
// it without depending on the native driver report (which is empty when the core was built outside
// a git checkout). -Parmsx2.commit wins: a build from a copied source tree with no .git
// passes it, since git cannot be asked there. Otherwise it is the short hash of HEAD of the
// checkout this build is in, or "" if there is none. Anything that is not a hex hash is dropped so
// the value can never break the generated source.
val armsx2GitCommit: Provider<String> = providers.gradleProperty("armsx2.commit").orElse(
    providers.provider {
        val repoRoot = rootDir.resolve("../..").canonicalFile
        if (!repoRoot.resolve(".git").exists()) {
            ""
        } else {
            runCatching {
                providers.exec {
                    commandLine("git", "-C", repoRoot.path, "rev-parse", "--short=10", "HEAD")
                    isIgnoreExitValue = true
                }.standardOutput.asText.get()
            }.getOrDefault("")
        }
    },
).map { raw -> raw.trim().takeIf { Regex("[0-9a-fA-F]{7,40}").matches(it) }?.lowercase() ?: "" }
// Home-screen label. The nightly overrides this with @string/app_name_nightly so the two installs
// are distinguishable; everything else keeps the localized default.
val armsx2AppLabel = providers.gradleProperty("armsx2.appLabel").orElse("@string/app_name")
val armsx2SigningPropertiesFile = rootProject.file("armsx2_keystore.properties")
val armsx2SigningProperties = Properties().apply {
    if (armsx2SigningPropertiesFile.isFile) {
        armsx2SigningPropertiesFile.inputStream().use(::load)
    }
}
fun armsx2SigningProperty(name: String): String? = armsx2SigningProperties.getProperty(name)?.takeIf { it.isNotBlank() }
val armsx2PlaySigningReady = listOf("storeFile", "storePassword", "keyAlias", "keyPassword")
    .all { armsx2SigningProperty(it) != null }

if (armsx2SigningPropertiesFile.isFile && !armsx2PlaySigningReady) {
    throw GradleException("armsx2_keystore.properties is missing one or more required signing keys.")
}

// Runtime resources (fonts, icons, the controller DB) have a single canonical copy
// at <repo>/bin/resources — the same tree the desktop/Linux build ships via
// pcsx2_copy_runtime_resources. Rather than commit a third drifting copy under
// src/main/assets, generate the APK's assets/resources from it at build time.
// The app copies assets/resources into the data folder for the core. Anything
// Android-only goes under src/main/assets/resources, and AGP merges the roots.
//
// The GS shaders, the GameDB, the mobile GameDB overlay and patches.zip are compiled
// into the core (ARMSX2_EMBED_RESOURCES), so they are left out here. GameIndex.yaml is
// still packed, at the assets root where nothing copies it, for the app's own
// reader (CoverRegionIndex).
val generateSharedResources by tasks.registering(Sync::class) {
    val repoRoot = rootProject.layout.projectDirectory.dir("../..")
    from(repoRoot.dir("bin/resources")) {
        exclude("shaders/**")
        exclude("GameIndex.yaml")
        // The desktop builds' emoji font. Nothing on Android loads it: the in-game overlay seeds
        // Roboto only (ImGuiManager::LoadFontData), and the app draws emoji with the system's font.
        exclude("fonts/Twemoji*")
        into("resources")
    }
    from(repoRoot.file("bin/resources/GameIndex.yaml"))
    into(layout.buildDirectory.dir("generated/sharedResources"))
}

// The About screen's license texts. GPL.html and ThirdPartyLicenses.html are the files the desktop
// About dialog opens; like the runtime resources above they are copied from bin/docs at build time,
// so there is no second copy to drift. They land in assets/licenses beside android.html, the
// Android app's own list, which is committed under src/main/assets/licenses.
val generateLicenseDocs by tasks.registering(Sync::class) {
    from(rootProject.layout.projectDirectory.dir("../../bin/docs")) {
        include("GPL.html", "ThirdPartyLicenses.html")
    }
    from(rootProject.layout.projectDirectory.dir("../../3rdparty/lsfg-hexagon")) {
        include("LICENSE", "THIRD_PARTY_NOTICES.md", "LICENSES/*.txt")
        into("lsfg-hexagon")
    }
    into(layout.buildDirectory.dir("generated/licenseDocs/licenses"))
}

// AGP 9.2.1 rejects a Provider in assets.srcDir (the sourceSets block below uses a concrete path),
// so wire the dependency bmd's Provider form would have carried implicitly. The generated assets
// dir is consumed by several AGP tasks — asset merge AND lint's model/analyze passes — so declare
// generateSharedResources as a dependency of every one, plus the preBuild anchor. Gradle 9's strict
// validation fails the build otherwise ("uses this output without declaring a dependency").
tasks.matching { t ->
    t.name == "preBuild" || t.name.endsWith("Assets") || t.name.contains("Lint")
}.configureEach {
    dependsOn(generateSharedResources, generateLicenseDocs)
}

// The second-screen panels: a folder for each game in panels/ at the top of the repository, with its page in page/, the
// page's tests in test/, and a Panel.def. The enum PanelGame is made from the Panel.def files, as the native code's list
// of games is (pcsx2/GamePanels/CMakeLists.txt).
val armsx2PanelFolders: List<File> = rootProject.layout.projectDirectory.dir("../../panels").asFile
    .listFiles { folder -> folder.resolve("Panel.def").isFile }.orEmpty().sortedBy { it.name }

abstract class GeneratePanelGames @Inject constructor(private val exec: ExecOperations) : DefaultTask() {
    @get:InputFiles
    @get:PathSensitive(PathSensitivity.RELATIVE)
    abstract val definitions: ConfigurableFileCollection

    @get:InputFiles
    @get:PathSensitive(PathSensitivity.RELATIVE)
    abstract val frames: ConfigurableFileCollection

    @get:InputFile
    @get:PathSensitive(PathSensitivity.RELATIVE)
    abstract val generator: RegularFileProperty

    @get:Input
    abstract val cmake: Property<String>

    @get:OutputDirectory
    abstract val outputDirectory: DirectoryProperty

    @TaskAction
    fun generate() {
        exec.exec {
            commandLine(cmake.get(), "-DOUTPUT_DIR=${outputDirectory.get().asFile.absolutePath}", "-P", generator.get().asFile)
        }
        val panel = Regex("""PANEL\(\s*(\w+)\s*,\s*(.+)\)""")
        val disc = Regex("""DISC\(\s*(\w+)\s*,\s*"[^"]*"\s*,\s*0x[0-9A-Fa-f]+\s*\)""")
        val games = StringBuilder()
        val names = HashSet<String>()
        val discs = ArrayList<Pair<String, String>>() // the game and where its line is
        for (file in definitions.files.sortedBy { it.parentFile.name }) {
            file.readLines().forEachIndexed { number, line ->
                val code = line.substringBefore("//").trim()
                val where = "${file.path}:${number + 1}"
                val found = panel.matchEntire(code)
                if (found != null) {
                    val (name, page) = found.destructured
                    if (!names.add(name)) throw GradleException("$where: there is a PANEL($name) already")
                    games.append("    // panels/${file.parentFile.name}/Panel.def\n    $name({ $page }),\n")
                } else if (code.isNotEmpty()) {
                    val of = disc.matchEntire(code) ?: throw GradleException("$where: neither PANEL(name, page) nor DISC(name, serial, checksum): $line")
                    discs.add(of.groupValues[1] to where)
                }
            }
        }
        for ((name, where) in discs) {
            if (name !in names) throw GradleException("$where: DISC($name) is for a game without a PANEL line")
        }
        val out = outputDirectory.get().asFile.resolve("com/armsx2/gamepanel")
        out.mkdirs()
        out.resolve("PanelGame.kt").writeText(
            "// Made from panels/*/Panel.def.\n\npackage com.armsx2.gamepanel\n\n" +
                "/** The games that have a panel, and what draws it: GamePanels::Game. */\n" +
                "@androidx.annotation.Keep\ninternal enum class PanelGame(val gauges: (() -> GameGauges)?) {\n    None(null),\n$games}\n",
        )
    }
}

// Private, optional Discord SDK location. Set by release CI; absent in every public clone.
// Deliberately not a product flavour: one release variant, and the only difference is whether this
// directory was there at build time.
val armsx2DiscordSdkDir: String? =
    (System.getenv("DISCORD_SDK_DIR") ?: providers.gradleProperty("DISCORD_SDK_DIR").orNull)
        ?.takeIf { File(it, "include/discordpp.h").isFile }

android {
    namespace = "com.armsx2"
    compileSdk = 37
    ndkVersion = armsx2NdkVersion.get()

    defaultConfig {
        applicationId = armsx2ApplicationId.get()
        manifestPlaceholders["appLabel"] = armsx2AppLabel.get()
        minSdk = armsx2MinSdk.get().toInt()
        targetSdk = 37
        versionCode = providers.gradleProperty("armsx2.versionCode").orNull?.toInt() ?: 1088
        versionName = providers.gradleProperty("armsx2.versionName").orNull ?: "2.6.1"
        // Which release stream this APK came from: "stable" or "nightly". Read by the in-app
        // updater instead of inferring it from versionCode magnitude.
        buildConfigField("String", "CHANNEL", "\"${armsx2Channel.get()}\"")
        buildConfigField("String", "GIT_COMMIT", "\"${armsx2GitCommit.get()}\"")

        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        ndk {
            abiFilters.add("arm64-v8a")
        }
    }

    signingConfigs {
        create("playRelease") {
            armsx2SigningProperty("storeFile")?.let { storeFile = rootProject.file(it) }
            storePassword = armsx2SigningProperty("storePassword")
            keyAlias = armsx2SigningProperty("keyAlias")
            keyPassword = armsx2SigningProperty("keyPassword")
        }
    }

    // The SDK's .so comes from the private directory, never from the repository.
    sourceSets {
        getByName("main") {
            if (armsx2DiscordSdkDir != null) jniLibs.srcDir(armsx2DiscordSdkDir)
            armsx2PanelFolders.forEach { kotlin.srcDir(it.resolve("page")) }
        }
        getByName("test") {
            armsx2PanelFolders.forEach { kotlin.srcDir(it.resolve("test")) }
        }
    }

    testOptions {
        unitTests {
            // Let android.util.Log and friends no-op in JVM unit tests instead of throwing; the
            // catalog tests exercise warning paths (schema rejection) that log.
            isReturnDefaultValues = true
        }
    }

    packaging {
        jniLibs {
            // The Discord .aar ships this .so AND the private dir supplies an identical copy for CMake
            // to link against. Byte-identical (same file, extracted from the same .aar), so taking
            // either is correct — without this the merger fails on the duplicate.
            pickFirsts += "**/libdiscord_partner_sdk.so"
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            // Sign release with the debug keystore so it's installable on-device
            // without a separate signing config. NOT for distribution — the debug
            // keystore is well-known and not secure for Play Store uploads.
            // Replace with a real release signingConfig before publishing.
            signingConfig = if (armsx2PlaySigningReady) {
                signingConfigs.getByName("playRelease")
            } else {
                signingConfigs.getByName("debug")
            }
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )
            if (true) externalNativeBuild {
                cmake {
                    arguments += "-DANDROID=true"
                    arguments += "-DANDROID_STL=c++_static"
                    // Passed explicitly rather than relying on the environment leaking through to
                    // the CMake invocation, so a build is reproducible from the Gradle property
                    // alone. Absent = Discord compiles out.
                    armsx2DiscordSdkDir?.let { arguments += "-DDISCORD_SDK_DIR=$it" }
                    arguments += "-DCMAKE_BUILD_TYPE=Release"
                    armsx2PineDebugger.orNull?.let { arguments += "-DENABLE_PINE_DEBUGGER=$it" }
                    if (armsx2RecTestHooks.get() == "true")
                        arguments += "-DENABLE_RECOMPILER_TEST_HOOKS=ON"
                    // PGO (profile-guided optimization), opt-in via -Parmsx2.pgo:
                    //   generate -> instrumented build (writes .profraw on-device); LTO OFF
                    //              for a faster/cleaner instrument pass.
                    //   optimize -> consume the merged profile (-fprofile-use); LTO ON.
                    //   <unset>  -> normal release, LTO ON (unchanged).
                    val pgo = armsx2Pgo.get()
                    arguments += if (pgo == "generate") "-DLTO_PCSX2_CORE=OFF" else "-DLTO_PCSX2_CORE=ON"
                    val march = armsx2March.get().let { if (it.isBlank()) "" else " -march=$it" } +
                        armsx2MarchExtra.get().let { if (it.isBlank()) "" else " $it" }
                    arguments += "-DCMAKE_C_FLAGS=-O3 -g$march"
                    arguments += "-DCMAKE_CXX_FLAGS=-O3 -g$march"
                    if (pgo == "generate") arguments += "-DUSE_PGO_GENERATE=ON"
                    if (pgo == "optimize") {
                        arguments += "-DUSE_PGO_OPTIMIZE=ON"
                        val prof = armsx2PgoProfile.get()
                        if (prof.isNotBlank()) arguments += "-DARMSX2_PGO_PROFILE=$prof"
                    }
                }
            }
        }
        debug {
            // Keep PCSX2_DEBUG/VIXL_DEBUG defines (via CMAKE_BUILD_TYPE=Debug)
            // but compile at -O3 to match release's
            // codegen. -O0 was exposing a JIT-adjacent crash in MGS2 that
            // -O3 release didn't hit, which narrows the cause to stack/
            // uninitialised-local fragility rather than the debug defines.
            // -ffp-contract=off was previously kept for VU1 bit-exactness
            // but only affects C/C++ FP code, not JIT-emitted FMUL/FADD.
            // Removing it lets the compiler fuse a*b+c → FMADD in counters,
            // GS software renderer, SPU2 audio mixing, IPU, VIF unpack —
            // significant FP-heavy paths. JIT'd VU FMAC semantics are
            // unaffected because the recompiler emits explicit Fmul+Fadd.
            externalNativeBuild {
                cmake {
                    arguments += "-DANDROID=true"
                    arguments += "-DANDROID_STL=c++_static"
                    // Passed explicitly rather than relying on the environment leaking through to
                    // the CMake invocation, so a build is reproducible from the Gradle property
                    // alone. Absent = Discord compiles out.
                    armsx2DiscordSdkDir?.let { arguments += "-DDISCORD_SDK_DIR=$it" }
                    arguments += "-DCMAKE_BUILD_TYPE=Debug"
                    armsx2PineDebugger.orNull?.let { arguments += "-DENABLE_PINE_DEBUGGER=$it" }
                    val march = armsx2March.get().let { if (it.isBlank()) "" else " -march=$it" } +
                        armsx2MarchExtra.get().let { if (it.isBlank()) "" else " $it" }
                    arguments += "-DCMAKE_C_FLAGS=-O3 -g$march"
                    arguments += "-DCMAKE_CXX_FLAGS=-O3 -g$march"
                }
            }
        }
    }
    // Distribution split: the Play AAB (play flavor) stays scoped-storage /
    // SAF only — src/main/AndroidManifest.xml has NO MANAGE_EXTERNAL_STORAGE,
    // so play is Play-policy clean by construction. The sideloaded GitHub APK
    // (github flavor) merges src/github/AndroidManifest.xml, which adds
    // MANAGE_EXTERNAL_STORAGE back, and STORAGE_ALL_FILES gates the runtime
    // all-files / custom-folder path in the setup wizard. applicationId is left
    // to defaultConfig (driven by -Parmsx2.applicationId) so both flavors honor
    // the release/AAB pipeline's CLI override.
    flavorDimensions += "store"
    productFlavors {
        create("github") {
            dimension = "store"
            // Discord sign-in returns through a link only this build claims. With the GitHub, Play
            // and test builds installed side by side, a shared discord-<application id> link made
            // Android ask which app should take the result (or Discord pick one itself), and the
            // copy that started the sign-in never finished. Each redirect is registered for the
            // application in the Discord developer portal; the SDK only accepts schemes that start
            // with "discord-". Builds with another applicationId (nightly, test) share "-test".
            val discordScheme = if (armsx2ApplicationId.get() == "com.armsx2")
                "discord-1531447040435814411-github" else "discord-1531447040435814411-test"
            manifestPlaceholders["discordAuthScheme"] = discordScheme
            buildConfigField("String", "DISCORD_AUTH_SCHEME", "\"$discordScheme\"")
            buildConfigField("boolean", "STORAGE_ALL_FILES", "true")
            // In-app GitHub-release updater. Github flavor only — Play forbids self-updating,
            // so the real updater + REQUEST_INSTALL_PACKAGES live in src/github and this stays
            // false for play (which uses the src/play no-op stub).
            buildConfigField("boolean", "IN_APP_UPDATER", "true")
            // LSFG frame generation is in both flavours. Its code comes from Eden and lsfg-vk
            // (GPL-3.0-or-later) and DXVK (zlib); nothing from a "No Play Store" app. It runs only
            // on the Lossless.dll the user imports from their own copy, so nothing of Lossless
            // Scaling ships, and nothing executable is downloaded.
            externalNativeBuild { cmake { arguments += "-DARMSX2_ENABLE_LSFG=ON" } }
        }
        create("play") {
            dimension = "store"
            // Its own Discord sign-in link; see the github flavour.
            manifestPlaceholders["discordAuthScheme"] = "discord-1531447040435814411-play"
            buildConfigField("String", "DISCORD_AUTH_SCHEME", "\"discord-1531447040435814411-play\"")
            buildConfigField("boolean", "STORAGE_ALL_FILES", "false")
            buildConfigField("boolean", "IN_APP_UPDATER", "false")
            externalNativeBuild { cmake { arguments += "-DARMSX2_ENABLE_LSFG=ON" } }
        }
    }
    // Merge the generated bin/resources tree in as a second assets root. Passing
    // the task's output provider (not a bare path) makes AGP's asset-merge tasks
    // depend on generateSharedResources, so the tree is materialized before it is
    // packaged. destinationDir is .../resources; its parent is the assets root.
    sourceSets.named("main") {
        // Concrete File — AGP 9.2.1's SourceSet API rejects Provider instances (bmd's
        // `generateSharedResources.map { }` form throws "cannot add Provider instances"). The
        // task dependency that materialises this tree is wired via tasks.matching above.
        assets.srcDir(layout.buildDirectory.dir("generated/sharedResources").get().asFile)
        assets.srcDir(layout.buildDirectory.dir("generated/licenseDocs").get().asFile)
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_11
        targetCompatibility = JavaVersion.VERSION_11
    }
    // NATIVE BUILD DISABLED for the recovered tree: the prebuilt native .so files
    // (extracted from vc1063 into src/main/jniLibs/arm64-v8a) are packaged directly,
    // so UI/Kotlin iteration doesn't require recompiling the C++ core. Re-enable this
    // block (and the per-buildType cmake blocks above) to rebuild native from source.
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.31.6"
        }
    }
    buildFeatures {
        // Generated BuildConfig.DEBUG used by Main.kt's debug-only auto-boot
        // path. AGP 8 made this opt-in.
        buildConfig = true
    }

    packaging {
        jniLibs {
            // libadrenotools requires `useLegacyPackaging = true` so the
            // hook .so files (hook_impl, main_hook, file_redirect_hook,
            // gsl_alloc_hook) get extracted to ApplicationInfo.nativeLibraryDir
            // at install time. Without this, AGP leaves them inside the apk
            // and adrenotools' linker-namespace bypass can't find them by
            // path — the custom Vulkan driver load silently falls back to
            // the system loader.
            useLegacyPackaging = true
        }
    }
}

val armsx2CmakeVersion = android.externalNativeBuild.cmake.version
val panelSdk = androidComponents.sdkComponents.sdkDirectory
val generatePanelGames by tasks.registering(GeneratePanelGames::class) {
    definitions.from(rootProject.fileTree("../../panels") { include("*/Panel.def") })
    frames.from(rootProject.fileTree("../../panels") { include("*/Frame.def") })
    frames.from(rootProject.fileTree("../../pcsx2/GamePanels") { include("*.def", "Fields.inc") })
    generator.set(rootProject.layout.projectDirectory.file("../../pcsx2/GamePanels/GenerateFrames.cmake"))
    cmake.set(panelSdk.map { sdk ->
        val bin = sdk.dir("cmake/$armsx2CmakeVersion/bin").asFile
        listOf("cmake", "cmake.exe").map { bin.resolve(it) }.firstOrNull { it.isFile }?.absolutePath ?: "cmake"
    })
}

androidComponents {
    onVariants { variant ->
        variant.sources.kotlin!!.addGeneratedSourceDirectory(generatePanelGames, GeneratePanelGames::outputDirectory)
    }
}

composeCompiler {
    // Keep R8 enabled while avoiding AGP's incompatible built-in Kotlin
    // compose-group-mapping producer. Source/line mappings remain preserved.
    includeComposeMappingFile.set(false)
}

// Android Studio's "Build > Clean Project" runs the `clean` task, but AGP
// leaves `app/.cxx/` (the CMake/Ninja workspace) in place. Stale .cxx state
// can lead to ghost builds — old object files linking against newer headers,
// or vice versa. Wire `cleanCxx` into `clean` so the native build workspace
// gets wiped too.
tasks.register<Delete>("cleanCxx") {
    delete(layout.projectDirectory.dir(".cxx"))
}
tasks.named("clean") {
    dependsOn("cleanCxx")
}

// Fail the build on any window-based modal in the Compose UI.
//
// A Compose Dialog / AlertDialog / DropdownMenu / ModalBottomSheet is its own FOCUSED ANDROID
// WINDOW. It consumes gamepad KeyEvents before they reach MainActivity.dispatchKeyEvent, which is
// where every D-pad route in this app lives — so anything built on one is unreachable with a
// controller no matter what is inside it. It fails silently and only on hardware the author
// probably does not have: flawless on a touchscreen, completely dead on a handheld.
//
// That is not hypothetical. It is the 2.6.0 "can't remap buttons" bug, and by the time this check
// was written it had been reintroduced at two dozen separate call sites, several of which had
// carefully registered controller ids INSIDE the dialog window — code that looks like it works and
// cannot. Use PadModal instead (ui/common/PadModal.kt), which is authored at the call site and
// drawn by one host above every surface.
//
// A check rather than a test because every build runs it, and a unit test runs only when asked for.
//
// Escape hatch, if a genuine exception ever turns up: add the file's path to `allowed` below, with
// a comment saying why the pad does not need to reach it.
val checkNoWindowModals by tasks.registering {
    val sources = layout.projectDirectory.dir("src/main/java/com/armsx2")
    inputs.dir(sources)
    val pages = armsx2PanelFolders.map { it.resolve("page") }.filter { it.isDirectory }
    inputs.files(pages)
    outputs.upToDateWhen { true }
    doLast {
        val banned = Regex("""\b(AlertDialog|ModalBottomSheet|DropdownMenu)\s*\(|\bandroidx\.compose\.(material3|ui\.window)\.(AlertDialog|ModalBottomSheet|DropdownMenu|Dialog)\b""")
        val allowed = setOf<String>(
            // (empty — every modal in the app goes through PadModal)
        )
        val hits = mutableListOf<String>()
        (listOf(sources.asFile) + pages).flatMap { root -> root.walkTopDown().map { root to it }.toList() }
            .filter { (_, f) -> f.isFile && f.extension == "kt" }.forEach { (root, f) ->
            val rel = f.relativeTo(root).path
            if (rel in allowed) return@forEach
            f.readLines().forEachIndexed { i, line ->
                val code = line.substringBefore("//")
                if (banned.containsMatchIn(code)) hits += "$rel:${i + 1}: ${line.trim()}"
            }
        }
        if (hits.isNotEmpty()) {
            throw GradleException(
                buildString {
                    appendLine("Window-based modal found — a controller cannot reach it.")
                    appendLine()
                    appendLine("A Compose dialog/menu/sheet is its own focused Android window, so it eats gamepad")
                    appendLine("keys before MainActivity.dispatchKeyEvent — where all D-pad navigation lives. It")
                    appendLine("will look perfect on a touchscreen and be completely dead on a handheld.")
                    appendLine()
                    appendLine("Use PadModal / ConfirmOverlay / NotifyOverlay (ui/common/PadModal.kt) instead.")
                    appendLine()
                    hits.forEach { appendLine("  $it") }
                },
            )
        }
    }
}
tasks.named("preBuild") { dependsOn(checkNoWindowModals) }

dependencies {
    // Discord Social SDK. Its .aar's manifest declares RECORD_AUDIO plus foreground-service and
    // audio-settings permissions for its voice features, and the manifest merger folds them into
    // ARMSX2. RECORD_AUDIO is ours as well now (the emulated PS2 microphone reads the device's
    // microphone through Oboe), so AndroidManifest.xml keeps it and "Microphone" on the Play listing
    // is accurate. The others are removed there with tools:node="remove", since we ship none of
    // those features.
    // The .aar, not its unpacked pieces: this is what delivers the SDK's manifest entries, its
    // consumer proguard rules and its transitive dependencies. Reconstructing those by hand cost
    // three separate bugs (boot crash, missing <queries>, missing androidx.browser).
    // Only when a private SDK directory was supplied. A public clone has none, so the whole
    // feature compiles out rather than failing to resolve — see DISCORD_SDK_DIR in cpp/CMakeLists.
    if (armsx2DiscordSdkDir != null) {
        implementation(group = "", name = "discord_partner_sdk", ext = "aar")
    }
    // REQUIRED by the Social SDK's authorization flow — its AuthenticationActivity drives sign-in
    // through Custom Tabs, and without these classes the OAuth round trip completes and the result
    // is then dropped on the Java side, with no error anywhere. Discord's Android guide lists it as
    // a dependency; we never got it because hand-staging the .aar bypasses the mechanism that
    // delivers a library's transitive dependencies. Third time that has bitten (proguard keeps,
    // <queries>, now this) — assume anything an .aar would have brought is missing until checked.
    implementation(libs.androidx.browser)

    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.appcompat)
    implementation(libs.material)

    //AndroidX Compose
    implementation(libs.androidx.activity.compose)
    implementation(platform(libs.androidx.compose.bom))
    implementation(libs.androidx.material3)
    implementation(libs.composeIcons.fontAwesome)
    implementation(libs.composeIcons.lineAwesome)

    implementation(libs.kotlin.reflect)
    implementation(libs.androidx.compose.ui.tooling.preview)
    implementation(libs.androidx.compose.foundation)
    implementation(libs.androidx.documentfile)
    implementation(libs.coil.compose)
    implementation(libs.coil.gif) // animated GIF / WebP / APNG (library background)
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.lifecycle.runtime.compose)

    // Remote play (com.armsx2.remoteplay): video, audio and player 2's input between two devices.
    implementation(libs.streamWebrtc)

    testImplementation(libs.junit)
    // Real org.json for JVM unit tests: the mockable android.jar stubs throw "not mocked", and
    // this artifact wins the classpath ordering, so catalog parsing tests exercise real behavior.
    testImplementation("org.json:json:20240303")
    androidTestImplementation(libs.androidx.junit)
    androidTestImplementation(libs.androidx.espresso.core)
    androidTestImplementation(platform(libs.androidx.compose.bom))
    androidTestImplementation("androidx.compose.ui:ui-test-junit4")
    debugImplementation(libs.androidx.compose.ui.tooling)
    debugImplementation("androidx.compose.ui:ui-test-manifest")
}
