// ScreenGeometry.swift — where the UI tests expect the app's picture (apps/mac/README.md, "The screen"; ooe-6502 issue
// 175): Settings ▸ Display's Integer scaling, the default, without the CRT look: the largest whole scale of the frame
// that fits the screen's view, centred, with black around it (a fraction only below 1x). Written here from that rule,
// not taken from the app, so a test that finds the picture by it checks the app against the rule.

import AppKit

/// The picture's rect in a view `view` device pixels big, from its top left, for a frame `frame` pixels big.
func integerPicture(in view: CGSize, frame: CGSize) -> CGRect {
    let fit = min(view.width / frame.width, view.height / frame.height)
    let k = fit >= 1 ? (fit + 1e-9).rounded(.down) : fit
    let w = (frame.width * k + 1e-6).rounded(.down), h = (frame.height * k + 1e-6).rounded(.down)
    return CGRect(x: ((view.width - w) / 2).rounded(.down), y: ((view.height - h) / 2).rounded(.down), width: w, height: h)
}

/// Device pixels a point on the display the app's window is on (the tests' Mac has one).
@MainActor
var devicePixelsPerPoint: CGFloat { NSScreen.main?.backingScaleFactor ?? 2 }
