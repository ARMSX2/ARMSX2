// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

import org.jetbrains.kotlin.gradle.dsl.JvmTarget

plugins {
    kotlin("jvm") version "2.1.20"
    application
}

repositories {
    mavenCentral()
}

val upstreamGamePanelsDir = file("../../android/app/src/main/java/com/armsx2/gamepanel")
val withNativeEntry = providers.gradleProperty("withNativeEntry").map { it.toBoolean() }.orElse(false)

kotlin {
    compilerOptions {
        jvmTarget.set(JvmTarget.JVM_17)
    }
}

java {
    sourceCompatibility = JavaVersion.VERSION_17
    targetCompatibility = JavaVersion.VERSION_17
}

sourceSets {
    main {
        kotlin {
            srcDir("src/main/kotlin")
            srcDir(upstreamGamePanelsDir)
            // Exclude only Android View/Looper/Activity host files; all 106+ game gauge files compile unmodified.
            exclude("GamePanel.kt", "GamePanelView.kt", "PanelBar.kt")
        }
        java {
            if (withNativeEntry.get()) {
                srcDir("src/native/java")
            }
        }
    }
}

dependencies {
    if (withNativeEntry.get()) {
        compileOnly("org.graalvm.sdk:nativeimage:24.1.2")
    }
}

application {
    mainClass.set("com.armsx2.gamepanel.JvmMainKt")
}

tasks.register<Jar>("fatJar") {
    archiveBaseName.set("armsx2-gamepanels")
    duplicatesStrategy = DuplicatesStrategy.EXCLUDE
    manifest {
        attributes["Main-Class"] = "com.armsx2.gamepanel.JvmMainKt"
    }
    from(sourceSets.main.get().output)
    dependsOn(configurations.runtimeClasspath)
    from({
        configurations.runtimeClasspath.get().filter { it.name.endsWith(".jar") }.map { zipTree(it) }
    })
}
