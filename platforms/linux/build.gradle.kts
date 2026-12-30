// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The Android app's screens as a Linux program. The app's own source is compiled where it lies, in ../android; this folder
// adds what Android would have provided. README.md says how the pieces fit.

import java.security.MessageDigest
import java.util.TreeSet
import org.gradle.process.ExecOperations

plugins {
    kotlin("jvm") version "2.4.0"
    id("org.jetbrains.kotlin.plugin.compose") version "2.4.0"
}

val compose = "1.13.0"
val app = file("../android/app/src")
val gen = layout.buildDirectory.dir("generated/app").get().asFile
val jars = layout.buildDirectory.dir("android").get().asFile

// Android's own source, built by Robolectric. Compiled against, never shipped whole: see android-classes.txt.
val androidSource: Configuration by configurations.creating { isTransitive = false }
// Remote play is hidden here but compiled with the rest, and names these classes. Not shipped.
val webrtcAar: Configuration by configurations.creating { isTransitive = false }
val webrtc = files(provider { zipTree(webrtcAar.singleFile).matching { include("classes.jar") } })

dependencies {
    androidSource("org.robolectric:android-all:17-robolectric-16653203")
    webrtcAar("io.getstream:stream-webrtc-android:1.3.10@aar")

    implementation(files(jars.resolve("android-classes.jar")).builtBy("androidClasses"))
    // The changed classes have to be found before the originals, and compileOnly is searched first.
    compileOnly(files(jars.resolve("android-classes.jar")).builtBy("androidClasses"))
    compileOnly(files(androidSource))
    compileOnly(webrtc)

    implementation("org.jetbrains.compose.ui:ui-desktop:$compose")
    implementation("org.jetbrains.compose.foundation:foundation-desktop:$compose")
    implementation("org.jetbrains.compose.animation:animation-desktop:$compose")
    implementation("org.jetbrains.compose.runtime:runtime-desktop:$compose")
    implementation("org.jetbrains.compose.material3:material3-desktop:1.13.0")
    implementation("org.jetbrains.skiko:skiko-awt-runtime-linux-arm64:0.156.1")
    implementation("org.jetbrains.androidx.lifecycle:lifecycle-viewmodel-compose:2.11.0")
    implementation("org.jetbrains.androidx.lifecycle:lifecycle-runtime-compose:2.11.0")
    implementation("br.com.devsrsouza.compose.icons:font-awesome-desktop:1.1.1")
    implementation("br.com.devsrsouza.compose.icons:line-awesome-desktop:1.1.1")
    implementation("org.jetbrains.kotlin:kotlin-reflect:2.4.0")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-core:1.10.2")
    implementation("org.json:json:20250517")
    implementation("androidx.annotation:annotation:1.9.1")
    // Coil 3 behind the app's Coil 2 calls; its network part takes our own small HTTP client.
    implementation("io.coil-kt.coil3:coil-compose-core-jvm:3.7.0")
    implementation("io.coil-kt.coil3:coil-network-core-jvm:3.7.0")

    testImplementation(kotlin("test-junit5"))
}

kotlin { jvmToolchain(25) }

// The app's files that are left out. README.md gives the reason for each.
val leftOut = listOf(
    "com/armsx2/Pasx2Application.kt",
    "com/armsx2/BootSplashActivity.kt",
    "kr/co/iefriends/pcsx2/MainActivity.java",
    "kr/co/iefriends/pcsx2/NativeApp.java",
    "org/libsdl/**",
)
val panelRoot = file("../../panels")
val panelFolders = panelRoot.listFiles { folder -> folder.resolve("Panel.def").isFile }
    .orEmpty().sortedBy { it.name }
val appCode = listOf(app.resolve("main/java"), app.resolve("github/java")) + panelFolders.map { it.resolve("page") }
fun leftOutOfApp(e: FileTreeElement) = appCode.any { e.file.startsWith(it) } && leftOut.any { p ->
    if (p.endsWith("/**")) e.path.startsWith(p.removeSuffix("**")) else e.path == p
}
sourceSets.main { java.srcDirs(appCode, gen); java.exclude(::leftOutOfApp) }
kotlin.sourceSets.main { kotlin.srcDirs(appCode); kotlin.exclude(::leftOutOfApp) }

val java25 = javaToolchains.launcherFor { languageVersion.set(JavaLanguageVersion.of(25)) }
fun tool(vararg args: Any) = listOf(java25.get().executablePath.asFile.path, file("tools/AndroidClasses.java").path) + args.map { it.toString() }

interface Exec { @get:Inject val exec: ExecOperations }
val run = objects.newInstance<Exec>().exec

// Use the same panel pages, frame layout and game names as Android. GamePanelNative
// resolves the reader's numeric IDs by name when the second display is opened.
val generatePanelGames by tasks.registering {
    val generator = file("../../pcsx2/GamePanels/GenerateFrames.cmake")
    val definitions = panelFolders.map { it.resolve("Panel.def") }
    val out = layout.buildDirectory.dir("generated/panels").get().asFile
    inputs.files(definitions, generator, fileTree(panelRoot) { include("*/Frame.def") },
        fileTree(generator.parentFile) { include("*.def", "Fields.inc") })
    outputs.dir(out)
    doLast {
        run.exec { commandLine("cmake", "-DOUTPUT_DIR=$out", "-P", generator) }
        val entry = Regex("""PANEL\(\s*(\w+)\s*,\s*(.+)\)""")
        val games = definitions.flatMap { it.readLines() }.mapNotNull { line ->
            val code = line.substringBefore("//").trim()
            if (!code.startsWith("PANEL")) return@mapNotNull null
            val (name, page) = requireNotNull(entry.matchEntire(code)) { "Invalid panel: $line" }.destructured
            "    $name({ $page }),"
        }
        require(games.isNotEmpty()) { "Missing panels/*/Panel.def" }
        out.resolve("kotlin/PanelGame.kt").writeText(
            "package com.armsx2.gamepanel\n\n@androidx.annotation.Keep\n" +
                "internal enum class PanelGame(val gauges: (() -> GameGauges)?) {\n    None(null),\n" +
                games.joinToString("\n") + "\n}\n")
    }
}
kotlin.sourceSets.main { kotlin.srcDir(generatePanelGames) }

val androidClasses by tasks.registering {
    val out = jars.resolve("android-classes.jar")
    inputs.files(androidSource, "android-classes.txt", "tools/AndroidClasses.java")
    outputs.file(out)
    doLast { run.exec { commandLine(tool("copy", out, file("android-classes.txt"), androidSource.singleFile)) } }
}

/** What the Android build generates (R, BuildConfig), and NativeApp with the settings calls sent to SettingsSync. */
val generateAppSources by tasks.registering {
    val version = providers.gradleProperty("armsx2.versionName").orElse(providers.exec {
        commandLine("git", "describe", "--tags", "--always"); isIgnoreExitValue = true
    }.standardOutput.asText.map { it.trim().ifEmpty { "0" } })
    val native = app.resolve("main/java/kr/co/iefriends/pcsx2/NativeApp.java")
    inputs.files(appCode, "native-app.txt")
    inputs.property("version", version)
    outputs.dir(gen)
    doLast {
        val used = sortedMapOf<String, TreeSet<String>>()
        val ref = Regex("""\bR\.(drawable|raw|font|layout|mipmap|xml|color|string|style|anim|id)\.(\w+)""")
        appCode.forEach { d -> d.walk().filter { it.extension == "kt" || it.extension == "java" }.forEach { f ->
            ref.findAll(f.readText()).forEach { used.getOrPut(it.groupValues[1]) { TreeSet() } += it.groupValues[2] }
        } }
        var id = 0
        gen.resolve("com/armsx2").mkdirs()
        gen.resolve("com/armsx2/R.java").writeText("package com.armsx2;\npublic final class R {\n" + used.entries.joinToString("") { (kind, names) ->
            "public static final class $kind {\n" + names.joinToString("") { "public static final int $it = ${++id};\n" } + "}\n"
        } + "}\n")
        gen.resolve("com/armsx2/BuildConfig.java").writeText("""
            package com.armsx2;
            public final class BuildConfig {
                public static final boolean LINUX = true, DEBUG = false, STORAGE_ALL_FILES = true, IN_APP_UPDATER = false;
                public static final String VERSION_NAME = "${version.get()}", CHANNEL = "stable", GIT_COMMIT = "${version.get().substringAfterLast("-g", "")}",
                    FLAVOR = "linux", BUILD_TYPE = "release", APPLICATION_ID = "com.armsx2", DISCORD_AUTH_SCHEME = "";
                public static final int VERSION_CODE = 1;
            }
        """.trimIndent())
        // native-app.txt: "name: Java statement" gives that native method a Java body here.
        var text = native.readText()
        file("native-app.txt").readLines().filter { it.isNotBlank() && !it.startsWith("#") }.forEach { line ->
            val (name, body) = line.split(":", limit = 2).map { it.trim() }
            val decl = Regex("""public static native (\w+) $name\(([^)]*)\);""")
            check(decl.findAll(text).count() == 1) { "NativeApp has no single native method $name" }
            text = decl.replace(text) { "public static ${it.groupValues[1]} $name(${it.groupValues[2]}) { $body }" }
        }
        gen.resolve("kr/co/iefriends/pcsx2").mkdirs()
        gen.resolve("kr/co/iefriends/pcsx2/NativeApp.java").writeText(text)
    }
}

tasks.withType<org.jetbrains.kotlin.gradle.tasks.KotlinCompile>().configureEach {
    dependsOn(generateAppSources)
    compilerOptions {
        // The app's warnings are read in the Android build.
        suppressWarnings.set(true)
        freeCompilerArgs.addAll("-opt-in=androidx.compose.ui.InternalComposeUiApi", "-opt-in=androidx.compose.ui.ExperimentalComposeUiApi", "-opt-in=org.jetbrains.skiko.ExperimentalSkikoApi")
    }
}
tasks.withType<JavaCompile>().configureEach { dependsOn(generateAppSources); options.isDeprecation = false; options.compilerArgs.add("-Xlint:none") }

/** The android.* classes that only have to exist: names and signatures, no code. */
val androidStubs by tasks.registering {
    val out = jars.resolve("android-stubs.jar")
    val compiled = sourceSets.main.get().output.classesDirs
    inputs.files(compiled, androidClasses, webrtc, "tools/AndroidClasses.java")
    outputs.file(out)
    doLast {
        run.exec { commandLine(tool("stub", out, androidSource.singleFile.path + ":" + webrtc.singleFile.path, jars.resolve("android-classes.jar"), *compiled.files.toTypedArray())) }
    }
}
val stubs = files(jars.resolve("android-stubs.jar")).builtBy(androidStubs)

/** Finds calls into android.* that would fail on the player's machine, where a missing method shows only when it is called. */
val checkLinks by tasks.registering {
    val classes = sourceSets.main.get().output.classesDirs
    inputs.files(classes, stubs, androidClasses, "tools/AndroidClasses.java")
    doLast { run.exec { commandLine(tool("check", *classes.files.filter { it.exists() }.toTypedArray(), jars.resolve("android-classes.jar"), jars.resolve("android-stubs.jar"))) } }
}
tasks.check { dependsOn(checkLinks) }

fun Task.collectFiles(kind: String, vararg local: String) {
    val own = local.map { file("../../bin/resources/fonts/$it") }
    val manifest = file("$kind.txt")
    val out = layout.buildDirectory.dir("ui-$kind").get().asFile
    inputs.files(own, manifest)
    outputs.dir(out)
    doLast {
        val downloads = manifest.readLines().filter { it.isNotBlank() && !it.startsWith("#") }
        val wanted = own.map { it.name } + downloads.map { it.substringBefore(' ') }
        out.mkdirs()
        out.listFiles().orEmpty().filter { it.name !in wanted }.forEach { it.delete() }
        own.forEach { it.copyTo(out.resolve(it.name), overwrite = true) }
        downloads.forEach { line ->
            val (name, sum, from) = line.split(" ")
            fun digest(bytes: ByteArray) = MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) }
            val target = out.resolve(name)
            if (target.isFile && digest(target.readBytes()) == sum) return@forEach
            val bytes = uri(from).toURL().openStream().use { it.readBytes() }
            val got = digest(bytes)
            check(got == sum) { "$from has SHA-256 $got, not $sum" }
            target.writeBytes(bytes)
        }
    }
}

val collectFonts by tasks.registering {
    collectFiles("fonts", "Roboto-Regular.ttf", "RobotoMono-Medium.ttf", "Twemoji.Mozilla.ttf")
}

val collectNotices by tasks.registering {
    collectFiles("notices", "Roboto-Regular-copyright", "Twemoji.Mozilla-license")
}

/** Everything the program needs on its class path, for package.sh. */
val collectJars by tasks.registering(Sync::class) {
    dependsOn(checkLinks)
    into(layout.buildDirectory.dir("ui-lib"))
    // The class path is in name order, and a few classes here replace a library's.
    from(tasks.jar) { rename { "0-ui.jar" } }
    // JetBrains publishes some of Google's libraries under the same file names.
    from(listOf(stubs, configurations.runtimeClasspath)) { eachFile { if (Regex("/org\\.jetbrains\\.(androidx|compose)\\.") in file.path) name = "jetbrains-$name" } }
}

// ---- Tests: the whole app with a stand-in for the core and the program around it ----

/** NativeApp and HostBridge with each native method sent to FakeCore. */
val fakeNatives by tasks.registering {
    val classes = tasks.compileJava.get().destinationDirectory
    val out = layout.buildDirectory.dir("fake").get().asFile
    inputs.files(tasks.compileJava, "tools/AndroidClasses.java")
    outputs.dir(out)
    doLast { run.exec { commandLine(tool("fake", out, "com.armsx2.linux.FakeCore", classes.get().asFile, "kr.co.iefriends.pcsx2.NativeApp", "com.armsx2.linux.HostBridge")) } }
}
tasks.test {
    useJUnitPlatform()
    forkEvery = 1 // The app is one of a kind in a process, as on a device.
    maxHeapSize = "512m"
    jvmArgs("--enable-native-access=ALL-UNNAMED", "-Djava.awt.headless=true")
    // The program's class path, in its order, behind the test's own classes.
    dependsOn(collectJars)
    val lib = layout.buildDirectory.dir("ui-lib").get().asFile
    classpath = files(fakeNatives) + sourceSets.test.get().output + files(provider { lib.listFiles().orEmpty().sortedBy { it.name } }) + classpath
    systemProperty("test.pictures", layout.buildDirectory.dir("test-pictures").get().asFile.path)
    systemProperty("test.app", app.path)
    dependsOn(collectFonts)
    systemProperty("test.fonts", layout.buildDirectory.dir("ui-fonts").get().asFile.path)
    testLogging { events("failed"); exceptionFormat = org.gradle.api.tasks.testing.logging.TestExceptionFormat.FULL }
}

// Native Image must see the same replacement classes first as the JVM tests.
tasks.register("nativeTestInputs") {
    dependsOn(tasks.testClasses, fakeNatives, collectFonts, collectJars)
    val classpath = tasks.test.get().classpath
    val path = layout.buildDirectory.file("native-test.classpath")
    doLast {
        path.get().asFile.writeText(classpath.filter { it.exists() && !it.name.startsWith("skiko-awt-runtime-") }.asPath)
    }
}
