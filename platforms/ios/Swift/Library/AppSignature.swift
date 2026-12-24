// AppSignature.swift — Whether iOS lets this copy of the app open files where they are
// SPDX-License-Identifier: GPL-3.0+

import Foundation

enum AppSignature {
    /// The ID the app was signed for, when that isn't exactly its bundle ID. The file picker's Open button
    /// may then do nothing for a file or folder opened in place, while a copy still arrives.
    static let otherID: String? = {
        guard let appID = signedAppID(), let bundleID = Bundle.main.bundleIdentifier else { return nil }
        return otherID(appID: appID, bundleID: bundleID)
    }()

    /// False where iOS is known to refuse folders: the signature is for another app, not a wildcard for this one.
    static let opensFolders = otherID.map { covers($0, bundleID: Bundle.main.bundleIdentifier ?? "") } ?? true

    /// An app ID is a team's prefix, a dot and the bundle ID.
    static func otherID(appID: String, bundleID: String) -> String? {
        guard let dot = appID.firstIndex(of: ".") else { return nil }
        let signed = String(appID[appID.index(after: dot)...])
        return signed == bundleID ? nil : signed
    }

    static func covers(_ signed: String, bundleID: String) -> Bool {
        signed.hasSuffix("*") && bundleID.hasPrefix(signed.dropLast())
    }

    private static func signedAppID() -> String? {
        typealias CreateFn = @convention(c) (CFAllocator?) -> Unmanaged<CFTypeRef>?
        typealias CopyFn = @convention(c) (CFTypeRef, CFString, UnsafeMutableRawPointer?) -> Unmanaged<CFTypeRef>?
        let everywhere = UnsafeMutableRawPointer(bitPattern: -2) // RTLD_DEFAULT
        guard let create = dlsym(everywhere, "SecTaskCreateFromSelf"),
              let copy = dlsym(everywhere, "SecTaskCopyValueForEntitlement"),
              let task = unsafeBitCast(create, to: CreateFn.self)(nil)?.takeRetainedValue() else { return nil }
        return unsafeBitCast(copy, to: CopyFn.self)(task, "application-identifier" as CFString, nil)?.takeRetainedValue() as? String
    }
}
