// AppVersionTests.swift — the pre-release label (the owner, 2026-12-11): the About panel's version and the window's
// title say "beta" exactly when the build carries the label, and read as before when it doesn't.

import Foundation
import Testing

@testable import OOEKit

@Test func aBetaBuildSaysBetaInTheAboutPanelAndTheTitle() {
    let v = AppVersion(info: ["CFBundleShortVersionString": "1.3.1", "CFBundleVersion": "202612111647",
                              "OOEPrerelease": "beta"])
    #expect(v.isPrerelease)
    #expect(v.aboutLine == "Version 1.3.1 beta (202612111647)")
    #expect(v.windowTitle(machine: "OO-2") == "One Off Emulator — OO-2 (beta)")
    #expect(v.windowTitle(machine: "OO-1") == "One Off Emulator — OO-1 (beta)")
}

@Test func aReleaseBuildReadsAsBefore() {
    for info: [String: Any] in [
        ["CFBundleShortVersionString": "1.3.1", "CFBundleVersion": "202612111647", "OOEPrerelease": ""],
        ["CFBundleShortVersionString": "1.3.1", "CFBundleVersion": "202612111647", "OOEPrerelease": "  "],
        ["CFBundleShortVersionString": "1.3.1", "CFBundleVersion": "202612111647"],
    ] {
        let v = AppVersion(info: info)
        #expect(!v.isPrerelease)
        #expect(v.shown == "1.3.1")
        #expect(v.aboutLine == "Version 1.3.1 (202612111647)")
        #expect(v.windowTitle(machine: "OO-2") == "One Off Emulator — OO-2")
        #expect(!v.aboutLine.contains("beta") && !v.windowTitle(machine: "OO-2").contains("beta"))
    }
}
