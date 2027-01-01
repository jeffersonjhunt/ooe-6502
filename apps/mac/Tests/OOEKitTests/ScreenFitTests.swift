// ScreenFitTests.swift — where the picture goes (OOEKit's ScreenFit, ooe-6502 issue 175): the default window, 960 x 720
// points on a 2x display (1920 x 1440 device pixels), shows 800 x 600 at a whole 2x, letterboxed, and 640 x 480 at 3x
// as before; the mouse maps onto 800 x 600's picture to its edges; and the window's fit is a whole multiple of the
// mode that fits the screen.

import CoreGraphics
import Testing

@testable import OOEKit

/// The default window's content in device pixels (OneOffEmulatorApp's 960 x 720 points, at 2x).
private let defaultView = CGSize(width: 1920, height: 1440)

@Test func pictureRectIsTheLargestWholeScaleAt800x600() {
    let r = ScreenFit.pictureRect(view: defaultView, frame: (800, 600))
    // 2x, not 2.4x: every pixel 2 x 2 device pixels, 160 and 120 of black around.
    #expect(r == CGRect(x: 160, y: 120, width: 1600, height: 1200))
    // With the CRT look too: a whole scale inside the glass, whatever the case and the border leave.
    let crt = ScreenFit.layout(view: defaultView, frame: (800, 600), scaling: .integer, crt: true)
    #expect(crt.scale == crt.scale.rounded() && crt.scale >= 1)
    #expect(crt.picture.width == 800 * crt.scale && crt.picture.height == 600 * crt.scale)
    #expect(crt.glass.contains(crt.picture) && CGRect(origin: .zero, size: defaultView).contains(crt.glass))
}

@Test func pictureRectIsThreeTimesAt640x480() {
    // The whole window, as the app before 1.8 drew it: 3x is whole already.
    #expect(ScreenFit.pictureRect(view: defaultView, frame: (640, 480)) == CGRect(origin: .zero, size: defaultView))
    for scaling in Scaling.allCases {
        #expect(ScreenFit.layout(view: defaultView, frame: (640, 480), scaling: scaling, crt: false).scale == 3)
    }
}

@Test func picturePointMapsThePictureAt800x600() {
    let r = ScreenFit.pictureRect(view: defaultView, frame: (800, 600))
    let at = { (x: CGFloat, y: CGFloat) in ScreenFit.picturePoint(CGPoint(x: x, y: y), picture: r, frame: (800, 600)) }
    // The corners' pixels, each edge's first and last device pixel.
    #expect(at(160, 120) == (0, 0, true))
    #expect(at(161.9, 121.9) == (0, 0, true))
    #expect(at(162, 122) == (1, 1, true))
    #expect(at(1759.5, 1319.5) == (799, 599, true))
    #expect(at(960, 720) == (400, 300, true))
    // Just off the picture: past its edges, and not on it.
    #expect(at(1760, 1320) == (800, 600, false))
    #expect(at(159.5, 700) == (-1, 290, false))
}

@Test func windowFitIsAWholeMultipleOfTheMode() {
    let fit = { (frame: (width: Int, height: Int), room: CGSize, crt: Bool) in
        ScreenFit.windowFit(preferred: CGSize(width: 960, height: 720), frame: frame, backing: 2, room: room, crt: crt)
    }
    let big = CGSize(width: 1512, height: 900), small = CGSize(width: 1440, height: 823)
    // 800 x 600 from the default window: 3x where the screen has room, else 2x; 640 x 480 stays 3x.
    #expect(fit((800, 600), big, false) == CGSize(width: 1200, height: 900))
    #expect(fit((800, 600), small, false) == CGSize(width: 800, height: 600))
    #expect(fit((640, 480), big, false) == CGSize(width: 960, height: 720))
    // Not even 1x fits: left alone.
    #expect(fit((800, 600), CGSize(width: 300, height: 200), false) == nil)
    // With the CRT look: the content holds the monitor, and its picture is the whole multiple asked for (the
    // smallest at least the default window's: 3x for 640 x 480, 2x for 800 x 600), or the largest below it that fits.
    let wide = CGSize(width: 2560, height: 1400)
    for (frame, room, k) in [((640, 480), big, 3), ((640, 480), small, 2), ((640, 480), wide, 3),
                             ((800, 600), big, 2), ((800, 600), small, 2), ((800, 600), wide, 2)] {
        guard let c = fit((frame.0, frame.1), room, true) else {
            Issue.record("no fit for \(frame) in \(room)")
            continue
        }
        #expect(c.width <= room.width && c.height <= room.height, "\(frame) in \(room): \(c)")
        let l = ScreenFit.layout(view: CGSize(width: c.width * 2, height: c.height * 2), frame: (frame.0, frame.1),
                                 scaling: .integer, crt: true)
        #expect(l.scale == CGFloat(k), "\(frame) in \(room): \(c), \(l.scale)x")
    }
}
