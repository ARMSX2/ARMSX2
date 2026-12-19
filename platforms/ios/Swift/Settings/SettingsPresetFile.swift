// SettingsPresetFile.swift — Import/export for user settings presets
// SPDX-License-Identifier: GPL-3.0+

import Foundation

/// A preset file that was read but not applied yet.
struct SettingsPresetImport {
    let name: String
    fileprivate let values: ParsedSettings

    @MainActor
    func changes(with presets: FoundPresets) -> [String] {
        let old = SettingsStore.shared.presetPicture
        let fileLines = presets.resetsEverything
            ? [] : values.changes(includesSkin: presets.settings.isEmpty)
        return fileLines + presets.changes(from: old, startingAt: values.picture(from: old))
    }

    @MainActor
    func apply(with presets: FoundPresets) {
        values.apply(includesSkin: presets.settings.isEmpty)
        presets.apply()
    }
}

enum SettingsPresetFileError: LocalizedError {
    case unreadableText
    case unsupportedVersion(String)
    case noSupportedSettings
    case invalidValue(section: String, key: String, value: String)

    var errorDescription: String? {
        switch self {
        case .unreadableText:
            return "The preset is not readable UTF-8 or ASCII text."
        case .unsupportedVersion(let version):
            return "This preset uses unsupported format version \(version)."
        case .noSupportedSettings:
            return "The file does not contain supported ARMSX2 preset settings."
        case .invalidValue(let section, let key, let value):
            return "Invalid value \"\(value)\" for [\(section)] \(key)."
        }
    }
}

enum SettingsPresetFile {
    static let formatVersion = 1

    @MainActor
    static func exportData(
        name: String,
        settings: SettingsStore = .shared
    ) -> Data {
        let safeName = name
            .replacingOccurrences(of: "\r", with: " ")
            .replacingOccurrences(of: "\n", with: " ")
            .trimmingCharacters(in: .whitespaces)
        let effectiveName = safeName.isEmpty ? "ARMSX2 Settings Preset" : safeName
        let text = """
        ; ARMSX2 iOS Settings Preset
        ; Unknown sections and keys are ignored by newer versions.

        [Preset]
        FormatVersion=\(formatVersion)
        Name=\(effectiveName)

        [Emulator]
        FastBoot=\(encode(settings.fastBoot))
        EnablePNACHCheats=\(encode(settings.enableCheats))
        WidescreenPatches=\(encode(settings.enableWidescreenPatches))
        FastCDVD=\(encode(settings.fastCDVD))

        [Graphics]
        FXAA=\(encode(settings.fxaa))
        CASMode=\(settings.casMode)
        CASSharpness=\(settings.casSharpness)
        AspectRatio=\(SettingsStore.aspectRatioName(for: settings.aspectRatio))
        QueueSize=\(settings.vsyncQueueSize)

        [VirtualPad]
        ButtonSkin=\(settings.controller.virtualPadSkin.rawValue)
        """
        return Data(text.utf8)
    }

    static func read(_ data: Data, fallbackName: String) throws -> SettingsPresetImport {
        guard let text = String(data: data, encoding: .utf8) ??
                String(data: data, encoding: .ascii) else {
            throw SettingsPresetFileError.unreadableText
        }

        let ini = INIValues(text: text)
        if let version = ini.value(section: "Preset", key: "FormatVersion"),
           version != String(formatVersion) {
            throw SettingsPresetFileError.unsupportedVersion(version)
        }

        let values = try ParsedSettings(ini: ini)
        guard values.fieldCount > 0 else {
            throw SettingsPresetFileError.noSupportedSettings
        }

        let declaredName = ini.value(section: "Preset", key: "Name")?
            .trimmingCharacters(in: .whitespacesAndNewlines)
        let name = declaredName?.isEmpty == false ? declaredName! : fallbackName
        return SettingsPresetImport(name: name, values: values)
    }

    private static func encode(_ value: Bool) -> String {
        value ? "true" : "false"
    }
}

fileprivate struct ParsedSettings {
    var fastBoot: Bool?
    var enableCheats: Bool?
    var widescreenPatches: Bool?
    var fastCDVD: Bool?
    var fxaa: Bool?
    var casMode: Int?
    var casSharpness: Int?
    var aspectRatio: Int?
    var queueSize: Int?
    var buttonSkin: VirtualPadSkin?

    var fieldCount: Int {
        [
            fastBoot != nil,
            enableCheats != nil,
            widescreenPatches != nil,
            fastCDVD != nil,
            fxaa != nil,
            casMode != nil,
            casSharpness != nil,
            aspectRatio != nil,
            queueSize != nil,
            buttonSkin != nil
        ].filter { $0 }.count
    }

    init(ini: INIValues) throws {
        fastBoot = try ini.bool(section: "Emulator", key: "FastBoot")
        enableCheats = try ini.bool(section: "Emulator", key: "EnablePNACHCheats")
        widescreenPatches = try ini.bool(section: "Emulator", key: "WidescreenPatches")
        fastCDVD = try ini.bool(section: "Emulator", key: "FastCDVD")
        fxaa = try ini.bool(section: "Graphics", key: "FXAA")
        casMode = try ini.int(section: "Graphics", key: "CASMode", range: 0...2)
        casSharpness = try ini.int(section: "Graphics", key: "CASSharpness", range: 0...100)
        queueSize = try ini.int(section: "Graphics", key: "QueueSize", range: 2...16)

        if let value = ini.value(section: "Graphics", key: "AspectRatio") {
            let normalized = value.trimmingCharacters(in: .whitespacesAndNewlines)
            switch normalized.lowercased() {
            case "stretch", "0":
                aspectRatio = 0
            case "auto 4:3/3:2", "1":
                aspectRatio = 1
            case "4:3", "2":
                aspectRatio = 2
            case "16:9", "3":
                aspectRatio = 3
            case "10:7", "4":
                aspectRatio = 4
            case "21:9", "5":
                aspectRatio = 5
            case "20:9", "6":
                aspectRatio = 6
            case "19.5:9", "7":
                aspectRatio = 7
            case "custom", "8":
                aspectRatio = 8
            default:
                throw SettingsPresetFileError.invalidValue(
                    section: "Graphics",
                    key: "AspectRatio",
                    value: value
                )
            }
        }

        if let value = ini.value(section: "VirtualPad", key: "ButtonSkin") {
            let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
            if let rawValue = Int(trimmed), let skin = VirtualPadSkin(rawValue: rawValue) {
                buttonSkin = skin
            } else if let skin = VirtualPadSkin.allCases.first(where: {
                $0.label.caseInsensitiveCompare(trimmed) == .orderedSame
            }) {
                buttonSkin = skin
            } else {
                throw SettingsPresetFileError.invalidValue(
                    section: "VirtualPad",
                    key: "ButtonSkin",
                    value: value
                )
            }
        }
    }

    func picture(from current: PresetPicture) -> PresetPicture {
        var picture = current
        if let fxaa { picture.fxaa = fxaa }
        if let casMode { picture.casMode = casMode }
        return picture
    }

    /// Everything but FXAA and CAS, which `picture` covers.
    @MainActor
    func changes(includesSkin: Bool) -> [String] {
        let settings = SettingsStore.shared
        var lines: [String] = []
        func add(_ title: String, _ old: Bool, _ new: Bool?) {
            if let new, new != old { lines.append(presetChange(title, onOff(old), onOff(new))) }
        }
        add("Fast Boot", settings.fastBoot, fastBoot)
        add("Enable PNACH Cheats", settings.enableCheats, enableCheats)
        add("Widescreen Patches", settings.enableWidescreenPatches, widescreenPatches)
        add("Fast CDVD", settings.fastCDVD, fastCDVD)
        if let casSharpness, casSharpness != settings.casSharpness {
            lines.append(presetChange("CAS Sharpness", "\(settings.casSharpness)", "\(casSharpness)"))
        }
        if let aspectRatio, aspectRatio != settings.aspectRatio {
            func title(_ id: Int) -> String {
                SettingsOptions.aspectRatio.first { $0.id == id }?.title ?? "\(id)"
            }
            lines.append(presetChange("Aspect Ratio", title(settings.aspectRatio), title(aspectRatio)))
        }
        if let queueSize, queueSize != settings.vsyncQueueSize {
            lines.append(presetChange("Queue Size", "\(settings.vsyncQueueSize)", "\(queueSize)"))
        }
        if includesSkin, let buttonSkin,
           VPadSkinLibraryStore.shared.selectedSkinID != buttonSkin.descriptorID {
            lines.append(presetChange("Button Skin", VPadSkinLibraryStore.shared.selectedDescriptor.displayName,
                                      buttonSkin.label))
        }
        return lines
    }

    @MainActor
    func apply(includesSkin: Bool) {
        let settings = SettingsStore.shared
        settings.presetPicture = picture(from: settings.presetPicture)
        if let fastBoot { settings.fastBoot = fastBoot }
        if let enableCheats { settings.enableCheats = enableCheats }
        if let widescreenPatches { settings.enableWidescreenPatches = widescreenPatches }
        if let fastCDVD { settings.fastCDVD = fastCDVD }
        if let casSharpness { settings.casSharpness = casSharpness }
        if let aspectRatio { settings.aspectRatio = aspectRatio }
        if let queueSize { settings.vsyncQueueSize = queueSize }
        if includesSkin, let buttonSkin {
            VPadSkinLibraryStore.shared.selectSkin(id: buttonSkin.descriptorID)
            settings.controller.virtualPadSkin = buttonSkin
        }
    }
}

private struct INIValues {
    private var storage: [String: String] = [:]

    init(text: String) {
        var section = ""
        for rawLine in text.components(separatedBy: .newlines) {
            let line = rawLine.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !line.isEmpty, !line.hasPrefix(";"), !line.hasPrefix("#") else {
                continue
            }
            if line.hasPrefix("["), line.hasSuffix("]") {
                section = String(line.dropFirst().dropLast())
                    .trimmingCharacters(in: .whitespacesAndNewlines)
                continue
            }
            guard let separator = line.firstIndex(of: "=") else { continue }
            let key = String(line[..<separator]).trimmingCharacters(in: .whitespaces)
            let value = String(line[line.index(after: separator)...])
                .trimmingCharacters(in: .whitespaces)
            storage[Self.storageKey(section: section, key: key)] = value
        }
    }

    func value(section: String, key: String) -> String? {
        storage[Self.storageKey(section: section, key: key)]
    }

    func bool(section: String, key: String) throws -> Bool? {
        guard let value = value(section: section, key: key) else { return nil }
        switch value.lowercased() {
        case "true", "yes", "on", "1":
            return true
        case "false", "no", "off", "0":
            return false
        default:
            throw SettingsPresetFileError.invalidValue(section: section, key: key, value: value)
        }
    }

    func int(section: String, key: String, range: ClosedRange<Int>) throws -> Int? {
        guard let value = value(section: section, key: key) else { return nil }
        guard let parsed = Int(value), range.contains(parsed) else {
            throw SettingsPresetFileError.invalidValue(section: section, key: key, value: value)
        }
        return parsed
    }

    private static func storageKey(section: String, key: String) -> String {
        "\(section.lowercased()).\(key.lowercased())"
    }
}
