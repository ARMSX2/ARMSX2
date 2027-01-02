# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

"""Register the classes looked up by the host, Skiko and the Android resource and view model adapters."""

import json
import sys
import zipfile
from pathlib import Path


def classes(jar):
    with zipfile.ZipFile(jar) as archive:
        for name in archive.namelist():
            if name.endswith(".class") and not name.startswith("META-INF/"):
                yield name[:-6].replace("/", ".")


lib, output = map(Path, sys.argv[1:])
output.mkdir(parents=True, exist_ok=True)
skiko, = lib.glob("skiko-awt-[0-9]*.jar")
jni = [
    "com.armsx2.linux.HostBridge", "kr.co.iefriends.pcsx2.NativeApp", "com.armsx2.BiosInfo",
    "com.armsx2.gamepanel.GamePanelNative", "com.armsx2.gamepanel.PictureReceiver",
    "java.lang.String", "java.lang.Object", "java.lang.Long", "kotlin.Pair",
    "org.jetbrains.skia.VulkanMemoryAllocator$Allocation", "kotlin.jvm.functions.Function0",
    "java.util.Iterator", "java.io.OutputStream", "java.lang.Float", "java.lang.Boolean",
    "java.lang.System", "java.lang.Throwable", "java.lang.RuntimeException",
]
jni.extend(name for name in classes(skiko)
           if "$" not in name and name.startswith(("org.jetbrains.skia.", "org.jetbrains.skiko.")))
reflection = ["com.armsx2.R", "android.view.MotionEvent", "android.view.KeyEvent"]
reflection.extend(name for name in classes(lib / "0-ui.jar")
                  if name.startswith("com.armsx2.R$") or name.endswith("ViewModel"))

for filename, names, flags in [
    ("jni-config.json", jni, dict(allDeclaredMethods=True, allDeclaredFields=True)),
    ("reflect-config.json", reflection, dict(allPublicClasses=True, allPublicFields=True)),
]:
    entries = [dict(name=name, allDeclaredConstructors=True, **flags) for name in sorted(names)]
    (output / filename).write_text(json.dumps(entries, indent=2) + "\n")
