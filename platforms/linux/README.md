# The Android app's screens on Linux

This compiles the Kotlin screens of `platforms/android` into a GraalVM Native Image shared library. Put the resulting
`ui` directory beside `armsx2-sdl` or `armsx2-qt`. Both frontends use the same `ui/libui.so` through the JNI
Invocation API. Rebuild the image and host together when HostBridge changes.

| Launch | Interface |
| --- | --- |
| `armsx2-qt` or `armsx2-sdl` without arguments | Kotlin library when installed |
| `armsx2-qt -bigpicture` or `armsx2-sdl -bigpicture` | Original Big Picture library and pause menu |
| `armsx2-qt -qtlegacy` | Qt desktop |

Both explicit choices bypass Kotlin for that process and override the saved startup preference without changing it.
SDL has no Qt desktop. Without the UI package each host keeps its existing startup defaults.
Direct disc launches still follow the host's startup settings unless a UI flag is supplied.

## Build

Use GraalVM Community JDK 25 on aarch64 Linux with CMake 3.20 or newer, Python 3, a C compiler and zlib development files.
Gradle reads the Android panel pages in `panels/*/page` and generates their Kotlin frame accessors with
`pcsx2/GamePanels/GenerateFrames.cmake`. Rebuild both the host and image after changing panel definitions.
Build the selected Linux frontend with `ENABLE_KOTLIN_UI=ON` and `KOTLIN_UI_JDK` pointing at the JDK for its JNI headers.

    JAVA_HOME=/path/to/graalvm-jdk-25 platforms/linux/package.sh /path/to/armsx2/ui

For the SDL tarball and Qt AppImage, build the image in the same checkout as the host, using
`build/bin/ui` as the output. The Linux workflows use `.github/workflows/scripts/linux/build-ui.sh` to pin the
ARM64 GraalVM toolchain. The packagers run `tools/stage_ui.py` to check native exports on the final executable
and copy the runtime files next to it. Native Image headers stay in the build tree. The SDL archive includes
the bundled patch database when the checkout has no downloaded copy.

For handhelds with only GLES, the SDL workflow runs this step before packaging on Ubuntu ARM64:

    bash .github/workflows/scripts/linux/stage-skiko-gl.sh build/bin/ui /usr/lib/aarch64-linux-gnu /usr/share/doc/libgl1/copyright

Skiko links to desktop OpenGL even when rendering with Vulkan. The script places the GL dispatch libraries
under `ui/native/gl` and checks that Skiko finds them there. The system still supplies libX11, Fontconfig,
EGL and the Vulkan driver. Direct display needs no running X server or Wayland compositor.

Native Image compiles the full application on the build machine. There is no cache training on the handheld.
`tools/native_metadata.py` registers the host and Skiko callbacks and classes accessed by reflection.
`native-image/reachability-metadata.json` declares the calls to setenv and open, the main dispatcher and the download protocols.
Update these when introducing new lookups by name, service providers or foreign function signatures.

    platforms/android/gradlew -p platforms/linux test

runs the JVM tests. They start the whole UI with a stand-in for the emulator (`FakeCore`) and a stand-in for the window
(`FakeHost`), press controller buttons, and leave a picture of each step in `build/test-pictures`.

    JAVA_HOME=/path/to/graalvm-jdk-25 platforms/linux/native-test.sh

compiles the same screen tests with Native Image. Each test runs in a fresh process with the fake core and a software
canvas. Images are in `build/native-test/pictures`. Keep each test independent of JUnit lifecycle hooks, since the native
test runner invokes the test methods directly. The host checks in `tests/kotlin-ui/run.py` exercise the real emulator
with a smaller UI. Neither suite replaces launching the packaged library on a device.

## How it fits together

- **The app.** Kotlin and Java are compiled straight from `platforms/android/app/src`. What differs on Linux is behind
  `BuildConfig.LINUX` there.
- **`android.*`.** The app names many Android classes. Those it needs to work are written by hand in
  `src/main/java/android` and `src/main/kotlin/androidx`, or copied from Android's own source, as listed in
  `android-classes.txt`. All others are generated without code, only so that the app's classes load.
  `tools/AndroidClasses.java` does the copying and generating, and its `check` mode finds a call to a method that no
  class has, which Java would otherwise report only when the call is made.
- **The host.** `HostBridge` handles input, window size, drawing and `PCSX2.ini`. The app also calls its own
  `NativeApp` and `GamePanelNative` methods in the executable.
- **Second screen.** With two monitors, Qt fullscreen and SDL on Wayland offer Android's second-screen switch
  in General settings. Games with an Android dashboard can show it on the other monitor. On a direct launch,
  the host checks for a second monitor and the saved preference before starting the UI for the panel.
  The same native image draws the dashboard and the menus. The window checks each picture against the
  current game and scene before telling the emulator which instruments it can hide. Disconnecting the
  monitor restores them. Direct Vulkan display on handhelds without a compositor uses a single screen.
- **Threads.** `HostBridge.run` stays in the UI thread's loop, which is Android's main thread to the app. Compose lays
  out and records a frame there as a Skia picture. The GS thread draws the last picture into the image it is given.
- **Settings.** `PCSX2.ini` is the master. At the start the app's settings are read from it. After a change in the app,
  `SettingsSync` writes only the keys that changed; what a launch pushes through `NativeApp.setSetting` goes nowhere.
  `native-app.txt` lists the native methods that are replaced for this. A game's own settings go to its file in
  `gamesettings`, and keys the app does not know stay there.
- **Controllers.** The global Controls and Hotkeys tabs use the active host's controller and hotkey lists.
  Bindings are lists in the base settings. The input layer captures physical buttons before menu remapping,
  and waits for the entire combination to be released. A game can still select a separate input profile.
  In the Kotlin UI, Save State & Exit uses Android's autosave slot even when automatic saving is off.
  The host's SaveStateOnShutdown option controls its separate resume file.
  When Qt starts a disc directly with the Kotlin interface enabled by the fullscreen UI preference, an existing
  resume file opens the same prompt as the library. Explicit state files, numbered slots and
  batch launches skip the prompt.
- **Files.** Android's file picker is `FilePicker`, a list in a panel that a controller works.
- **Fonts.** The program's Roboto and Twemoji, and those of `fonts.txt`. The system's fonts are not used, so that the
  UI looks the same everywhere.

## Files of the app that are left out

| File | Why |
|---|---|
| `com/armsx2/Pasx2Application.kt` | Android's start of the process. `LinuxUi.start` does what is needed of it here. |
| `com/armsx2/BootSplashActivity.kt` | A second Android activity for the intro video, with Android's video player. An empty class of that name stands in. |
| `kr/co/iefriends/pcsx2/MainActivity.java` | An activity the app no longer starts. A small class of that name stands in for the one method still called. |
| `kr/co/iefriends/pcsx2/NativeApp.java` | Compiled from a copy made by the build, with the methods of `native-app.txt` replaced. |
| `org/libsdl/**` | SDL's Android half. SDL is linked into the Linux program itself. |

## Licences of what the package brings along

Both release packages keep the runtime notices in `ui/notices`. The build copies the GraalVM toolchain's
legal files and collects notices found in the input jars into `libraries.txt`. Check `notices.txt` when
updating Skiko or the downloaded fonts. Android's existing license page remains in `ui/assets/licenses`.

- Android's own classes, Compose, Kotlin, Coil and Droid Sans Fallback: Apache-2.0.
- Noto and Nanum fonts: SIL Open Font License 1.1.
- Skia: BSD.
- The SDL package carries the GLVND notices in `ui/native/gl/copyright`.
- The icon sets and pictures are those of the Android app.
- The Java runtime: GPL-2.0 with the Classpath Exception.
