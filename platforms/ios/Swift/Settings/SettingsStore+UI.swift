// SettingsStore+UI.swift — UI/gamepad localization helpers
// SPDX-License-Identifier: GPL-3.0+

import Foundation
import SwiftUI

extension SettingsStore {
    func localized(_ key: String) -> String {
        appLanguage.localized(key)
    }

    func localized(format key: String, _ values: CVarArg...) -> String {
        String(format: localized(key), arguments: values)
    }

    var localizedLayoutDirection: LayoutDirection {
        appLanguage.layoutDirection
    }

    var numberLocale: Locale {
        appLanguage.numberLocale
    }
}

extension Date {
    func relativeOrDate(locale: Locale) -> String {
        locale.language.languageCode == "ckb"
            ? formatted(.dateTime.day().month().year().locale(locale))
            : formatted(.relative(presentation: .named).locale(locale))
    }
}

extension SettingsStore {
    static let _appLanguageConfig = Setting<AppLanguage>(
        section: "ARMSX2iOS/UI", key: "AppLanguage", default: .system,
        suppressible: false,
        codec: .rawString)
}
