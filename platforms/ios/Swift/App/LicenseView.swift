// LicenseView.swift — Third-party license display
// SPDX-License-Identifier: GPL-3.0+

import QuickLook
import SwiftUI

struct LicenseEntry: Identifiable {
    let id = UUID()
    let name: String
    let license: String
    let copyright: String
}

private let licenses: [LicenseEntry] = [
    LicenseEntry(name: "PCSX2", license: "GPL v3", copyright: "© 2002-2025 PCSX2 Dev Team"),
    LicenseEntry(name: "pontos2024/PCSX2_ARM64", license: "GPL v3", copyright: "ARM64 recompiler port"),
    LicenseEntry(name: "ARMSX2", license: "GPL v3", copyright: "© ARMSX2 contributors"),
    LicenseEntry(name: "SDL3", license: "zlib License", copyright: "© Sam Lantinga"),
    LicenseEntry(name: "VIXL", license: "BSD 3-Clause", copyright: "© ARM Ltd."),
    LicenseEntry(name: "fmt", license: "MIT", copyright: "© Victor Zverovich"),
    LicenseEntry(name: "zlib", license: "zlib License", copyright: "© Jean-loup Gailly, Mark Adler"),
    LicenseEntry(name: "zstd", license: "BSD", copyright: "© Meta Platforms, Inc."),
    LicenseEntry(name: "lz4", license: "BSD 2-Clause", copyright: "© Yann Collet"),
    LicenseEntry(name: "LZMA SDK", license: "Public Domain", copyright: "Igor Pavlov"),
    LicenseEntry(name: "libzip", license: "BSD 3-Clause", copyright: "© Dieter Baron, Thomas Klausner"),
    LicenseEntry(name: "FreeType", license: "FreeType License / GPL v2", copyright: "© The FreeType Project"),
    LicenseEntry(name: "HarfBuzz", license: "MIT", copyright: "© HarfBuzz contributors"),
    LicenseEntry(name: "SoundTouch", license: "LGPL v2.1", copyright: "© Olli Parviainen"),
    LicenseEntry(name: "cubeb", license: "ISC", copyright: "© Mozilla Foundation"),
    LicenseEntry(name: "cpuinfo", license: "BSD 2-Clause", copyright: "© Facebook, Inc."),
    LicenseEntry(name: "libchdr", license: "BSD 3-Clause", copyright: "© libchdr contributors"),
    LicenseEntry(name: "glad", license: "MIT", copyright: "© David Herberth"),
    LicenseEntry(name: "glslang", license: "BSD 3-Clause / Apache 2.0", copyright: "© The Khronos Group Inc."),
    LicenseEntry(name: "plutosvg", license: "MIT", copyright: "© plutosvg contributors"),
    LicenseEntry(name: "rcheevos", license: "MIT", copyright: "© RetroAchievements contributors"),
    LicenseEntry(name: "discord-rpc", license: "MIT", copyright: "© Discord Inc."),
    LicenseEntry(name: "Glass Ribbons Background", license: "MIT", copyright: "© 2025 Mart"),
]

#if ARMSX2_APP_STORE
private let appStoreLicenses: [LicenseEntry] = [
    LicenseEntry(name: "Dear ImGui", license: "MIT", copyright: "© Omar Cornut"),
    LicenseEntry(name: "librashader", license: "MPL 2.0 / GPL v3", copyright: "© SnowflakePowered"),
    LicenseEntry(name: "libretro slang shaders", license: "GPL, MIT and public domain", copyright: "Authors are listed in shaders/ATTRIBUTION.md"),
    LicenseEntry(name: "AMD FidelityFX CAS and FSR", license: "MIT", copyright: "© Advanced Micro Devices, Inc."),
    LicenseEntry(name: "RAISR filters", license: "BSD 3-Clause", copyright: "© Intel Corporation"),
    LicenseEntry(name: "libpng", license: "PNG Reference Library License v2", copyright: "© Cosmin Truta, Glenn Randers-Pehrson and others"),
    LicenseEntry(name: "libjpeg-turbo", license: "IJG / BSD 3-Clause", copyright: "© D. R. Commander and others"),
    LicenseEntry(name: "libwebp", license: "BSD 3-Clause", copyright: "© Google Inc."),
    LicenseEntry(name: "PlutoVG", license: "MIT", copyright: "© Samuel Ugochukwu"),
    LicenseEntry(name: "FreeSurround", license: "GPL v2", copyright: "© Christian Kothe"),
    LicenseEntry(name: "Rapid YAML", license: "MIT", copyright: "© Joao Paulo Magalhaes"),
    LicenseEntry(name: "RapidJSON", license: "MIT", copyright: "© THL A29 Limited, Milo Yip"),
    LicenseEntry(name: "simpleini", license: "MIT", copyright: "© Brodie Thiesfield"),
    LicenseEntry(name: "fast_float", license: "MIT / Apache 2.0 / Boost", copyright: "© The fast_float authors"),
    LicenseEntry(name: "xxHash", license: "BSD 2-Clause", copyright: "© Yann Collet"),
    LicenseEntry(name: "stb", license: "MIT / Public Domain", copyright: "© Sean Barrett"),
    LicenseEntry(name: "Chaos Compiler Collection", license: "MIT", copyright: "© chaoticgd"),
    LicenseEntry(name: "GNU demangler", license: "GPL / LGPL", copyright: "© Free Software Foundation, Inc."),
    LicenseEntry(name: "Font Awesome Free", license: "CC BY 4.0 / SIL OFL 1.1", copyright: "© Fonticons, Inc."),
    LicenseEntry(name: "PromptFont", license: "SIL OFL 1.1", copyright: "© Yukari Hafner"),
    LicenseEntry(name: "Roboto", license: "SIL OFL 1.1", copyright: "© The Roboto Project Authors"),
    LicenseEntry(name: "Twemoji", license: "MIT / CC BY 4.0", copyright: "© Twitter, Mozilla Foundation"),
]
#else
private let appStoreLicenses: [LicenseEntry] = []
#endif

#if ARMSX2_PS2_MODE
private let ps2ModeLicenses: [LicenseEntry] = ARMSX2Media.isAvailable
    ? [LicenseEntry(name: "FFmpeg", license: "LGPL v2.1 or later", copyright: "© the FFmpeg developers, github.com/FFmpeg/FFmpeg, version 8.1.1")] : []
#else
private let ps2ModeLicenses: [LicenseEntry] = []
#endif

struct LicenseView: View {
    @Environment(\.uiAccentColour) private var accentColour
    @State private var licenseText: URL?

    var body: some View {
        let licenses = licenses + appStoreLicenses + ps2ModeLicenses
        SettingsForm(order: licenses.map(Self.targetID)) {
            SettingsGroup {
                ForEach(licenses) { entry in
                    VStack(alignment: .leading, spacing: 4) {
                        Text(entry.name)
                            .font(.headline)
                        Text(entry.license)
                            .font(.subheadline)
                            .foregroundStyle(accentColour)
                        Text(entry.copyright)
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                    .padding(.vertical, 2)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .contentShape(Rectangle())
                    .controllerAccessibilityActionTarget(
                        label: entry.name,
                        activationFeedback: .boundary
                    ) {}
#if ARMSX2_PS2_MODE
                    .ps2Details(entry.copyright, value: entry.license)
#endif
                    .settingsRow(Self.targetID(entry))
                }
            }
        }
        .navigationTitle(SettingsStore.shared.localized("Licences & Credits"))
        .navigationBarTitleDisplayMode(.inline)
#if ARMSX2_APP_STORE
        .toolbar {
            Menu("Full Texts", systemImage: "doc.text") {
                Link("Source Code", destination: URL(string: "https://github.com/ARMSX2/ARMSX2/commit/\(ARMSX2Bridge.appCommit())")!)
                Button("GPL v3") { licenseText = Bundle.main.url(forResource: "GPL", withExtension: "html") }
                Button("Third-Party Licences") {
                    licenseText = Bundle.main.url(forResource: "ThirdPartyLicenses", withExtension: "html")
                }
                if let text = Bundle.main.url(forResource: "LGPL", withExtension: "txt") {
                    Button("LGPL v2.1") { licenseText = text }
                }
            }
        }
#else
        .toolbar {
            if let text = Bundle.main.url(forResource: "LGPL", withExtension: "txt") {
                Button("LGPL v2.1", systemImage: "doc.text") { licenseText = text }
            }
        }
#endif
        .quickLookPreview($licenseText)
    }

    private static func targetID(_ entry: LicenseEntry) -> String {
        "settings.licenses.\(entry.name)"
    }
}
