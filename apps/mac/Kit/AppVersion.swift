// AppVersion.swift — OOEKit: the app's version as the About panel and the machine's window show it, with its
// pre-release label (the owner, 2026-12-11: oocs docs/releases.md, "Pre-release versions").
//
// The version stays numeric (MARKETING_VERSION, as macOS wants) and the build number is already unique (the build's
// UTC time). A build handed out before its release carries a label, "beta", from project.yml's OOE_PRERELEASE through
// the Info.plist key OOEPrerelease: the About panel says "Version 1.3.1 beta (202612111647)" and the window's title
// "One Off Emulator beta — OO-2". The release leaves the label empty, and both read as they always have. The label
// follows the app's name, not the machine's, because the toolbar cuts a long title short at the window's first size
// ("One Off Emulator — OO-2..."): there it stays in sight.

import Foundation

public struct AppVersion: Equatable, Sendable {
    /// The Info.plist key the label comes in (project.yml's OOE_PRERELEASE).
    public static let labelKey = "OOEPrerelease"
    /// The app's name, as the window's title starts.
    public static let appName = "One Off Emulator"

    /// CFBundleShortVersionString: "1.3.1".
    public let version: String
    /// CFBundleVersion: the build number.
    public let build: String
    /// The pre-release label, "beta"; empty in a release.
    public let label: String

    public init(version: String, build: String, label: String) {
        self.version = version
        self.build = build
        self.label = label.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    /// From an Info.plist's dictionary (Bundle.main.infoDictionary): no key, or an empty one, is a release.
    public init(info: [String: Any]) {
        self.init(version: info["CFBundleShortVersionString"] as? String ?? "",
                  build: info["CFBundleVersion"] as? String ?? "",
                  label: info[Self.labelKey] as? String ?? "")
    }

    /// A build handed out before its release.
    public var isPrerelease: Bool { !label.isEmpty }

    /// The version the About panel shows (its applicationVersion): "1.3.1 beta", or "1.3.1" in a release.
    public var shown: String { isPrerelease ? "\(version) \(label)" : version }

    /// The About panel's version line: "Version 1.3.1 beta (202612111647)".
    public var aboutLine: String { "Version \(shown) (\(build))" }

    /// The machine's window's title: "One Off Emulator beta — OO-2", or "One Off Emulator — OO-2" in a release.
    public func windowTitle(machine: String) -> String {
        (isPrerelease ? "\(Self.appName) \(label)" : Self.appName) + " — \(machine)"
    }
}
