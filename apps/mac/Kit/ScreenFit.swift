// ScreenFit.swift — OOEKit: where the machine's picture goes in the screen's view, the mouse on it, the window's
// size for it, and the phosphor it is shown in (ooe-6502 issue 175). Arithmetic only: the app's ScreenView draws what
// this says, and the tests hold it here.
//
// Everything is in the display's own pixels (device pixels: points times the backing scale), from the frame's size
// now (the card's screen mode: 640 x 480, or the OO-2's 800 x 600), never the fixed 640 x 480. A bitmap font's 1-pixel
// strokes are clean only when every one of the machine's pixels is the same whole number of the display's, so:
//
// - Integer (the default): the largest whole scale that fits, centred, black around it; a fraction only below 1x.
// - Sharp: the largest picture that fits, each display pixel shaded by how much of it each of the machine's pixels
//   covers (a whole-number prescale, then a smooth fit: the two are the same picture).
// - Stretch: the largest picture that fits, at a fraction (the app before 1.8: some pixels wider than others).
//
// With the CRT look the picture sits in the web page's monitor (apps/web/ui/src/styles/crt.css): the glass is the
// picture with a 4% border (the canvas at `inset: 4%`, 92% of the glass), and the dark case around the glass leaves it
// 5% of the glass's width at each side, 4.5% above and 2.8% below (`.mon`'s padding). The picture is fitted first,
// by the same scaling, into what the case and the border leave; the glass is drawn around it and the rest is the case.
//
// The window is fitted to the picture: at the start and when the mode or the look changes, its content becomes a
// whole multiple of the mode (with the monitor around it, with the look), the smallest at least as big as the size
// the person last gave the window (or its first), down to the largest that fits the screen. A window already
// fitted stays as it is; one that no multiple fits is left alone.

import CoreGraphics
import Foundation

/// How the frame is scaled to the screen (Settings ▸ Display).
public enum Scaling: String, CaseIterable, Identifiable, Sendable {
    case integer, sharp, stretch

    public var id: Self { self }
    public var title: String {
        switch self {
        case .integer: return "Integer"
        case .sharp: return "Sharp"
        case .stretch: return "Stretch"
        }
    }
}

/// The monitor's phosphor (Settings ▸ Display): the frame's own colours, or a monochrome monitor's, as the web page's
/// (apps/web/ui/src/crt/crt.ts: PHOSPHORS, and drawVideo()'s luma). It applies with the CRT look on or off.
public enum Phosphor: String, CaseIterable, Identifiable, Sendable {
    case colour, p1, p3, p4

    public var id: Self { self }
    public var title: String {
        switch self {
        case .colour: return "Colour"
        case .p1: return "P1"
        case .p3: return "P3"
        case .p4: return "P4"
        }
    }

    /// A mono phosphor's colour, 0-255; nil for the frame's own colours.
    public var rgb: (r: Int, g: Int, b: Int)? {
        switch self {
        case .colour: return nil
        case .p1: return (51, 255, 102)
        case .p3: return (255, 176, 0)
        case .p4: return (232, 238, 245)
        }
    }

    /// The glass's halo, the web's `--halo` (an inset 80 px glow): red, green, blue and alpha, 0-255.
    public var halo: (r: Int, g: Int, b: Int, a: Int) {
        switch self {
        case .colour: return (0x9B, 0xB7, 0xFF, 0x10)
        case .p1: return (0x33, 0xFF, 0x66, 0x14)
        case .p3: return (0xFF, 0xB0, 0x00, 0x14)
        case .p4: return (0xE8, 0xEE, 0xF5, 0x10)
        }
    }

    /// An RGBA frame through the phosphor, in place: each pixel's luma, (77 R + 150 G + 29 B) / 256, times the
    /// phosphor's colour / 256, in whole numbers as the page computes it. The frame's own colours are left.
    public func apply(_ px: UnsafeMutableBufferPointer<UInt8>) {
        guard let rgb else { return }
        var i = 0
        while i + 3 < px.count {
            let l = (77 * Int(px[i]) + 150 * Int(px[i + 1]) + 29 * Int(px[i + 2])) >> 8
            px[i] = UInt8((rgb.r * l) >> 8)
            px[i + 1] = UInt8((rgb.g * l) >> 8)
            px[i + 2] = UInt8((rgb.b * l) >> 8)
            px[i + 3] = 255
            i += 4
        }
    }
}

public enum ScreenFit {
    /// The picture's share of the glass (crt.css: the canvas at `inset: 4%`).
    public static let pictureInGlass: CGFloat = 0.92
    /// The case's margins around the glass, as shares of the glass's width (crt.css: `.mon`'s padding).
    public static let caseTop: CGFloat = 0.045, caseSide: CGFloat = 0.05, caseBottom: CGFloat = 0.028

    /// Where the picture and the glass go in a view, in device pixels, from the view's top left.
    public struct Layout: Equatable, Sendable {
        /// The picture: on whole pixels.
        public var picture: CGRect
        /// The glass around it (the CRT look's), or the picture itself without the look.
        public var glass: CGRect
        /// Device pixels for each of the frame's, across (and down: the frame's pixels are square).
        public var scale: CGFloat

        public init(picture: CGRect, glass: CGRect, scale: CGFloat) {
            self.picture = picture
            self.glass = glass
            self.scale = scale
        }
    }

    /// The picture's place in a view `view` device pixels big, for a frame `frame` pixels big, by `scaling`; with
    /// `crt`, inside the monitor's glass and case.
    public static func layout(view: CGSize, frame: (width: Int, height: Int), scaling: Scaling, crt: Bool) -> Layout {
        let fw = CGFloat(max(frame.width, 1)), fh = CGFloat(max(frame.height, 1))
        // The room the picture has: the whole view, or what the case and the glass's border leave.
        var room = view
        if crt {
            let glassWidth = min(view.width / (1 + 2 * caseSide), view.height / (fh / fw + caseTop + caseBottom))
            room = CGSize(width: glassWidth * pictureInGlass, height: glassWidth * fh / fw * pictureInGlass)
        }
        let fit = min(room.width / fw, room.height / fh)
        let scale = scaling == .integer && fit >= 1 ? (fit + 1e-9).rounded(.down) : fit
        let size = CGSize(width: (fw * scale + 1e-6).rounded(.down), height: (fh * scale + 1e-6).rounded(.down))
        guard crt else {
            let picture = CGRect(x: ((view.width - size.width) / 2).rounded(.down),
                                 y: ((view.height - size.height) / 2).rounded(.down), width: size.width, height: size.height)
            return Layout(picture: picture, glass: picture, scale: scale)
        }
        // The glass around the picture, centred across; down, the case's room shared as its margins are (more above).
        let gw = (size.width / pictureInGlass).rounded(), gh = (size.height / pictureInGlass).rounded()
        let gx = ((view.width - gw) / 2).rounded(.down)
        let gy = ((view.height - gh) * caseTop / (caseTop + caseBottom)).rounded(.down)
        let glass = CGRect(x: gx, y: max(gy, 0), width: gw, height: gh)
        let picture = CGRect(x: glass.minX + ((gw - size.width) / 2).rounded(.down),
                             y: glass.minY + ((gh - size.height) / 2).rounded(.down), width: size.width, height: size.height)
        return Layout(picture: picture, glass: glass, scale: scale)
    }

    /// The picture's rect without the CRT look: `layout(...).picture`.
    public static func pictureRect(view: CGSize, frame: (width: Int, height: Int), scaling: Scaling = .integer) -> CGRect {
        layout(view: view, frame: frame, scaling: scaling, crt: false).picture
    }

    /// The frame's pixel under a point (device pixels from the view's top left) on `picture`, the picture's rect
    /// for a frame `frame` pixels big: the pixel whose square holds the point, and whether the point is on the picture.
    /// Off it the pixel is past the frame's edge (negative, or the frame's size or more), as the mouse is sent while
    /// a button is held.
    public static func picturePoint(_ p: CGPoint, picture: CGRect, frame: (width: Int, height: Int)) -> (x: Int, y: Int, inside: Bool) {
        guard picture.width > 0, picture.height > 0 else { return (0, 0, false) }
        let x = Int(((p.x - picture.minX) * CGFloat(frame.width) / picture.width).rounded(.down))
        let y = Int(((p.y - picture.minY) * CGFloat(frame.height) / picture.height).rounded(.down))
        let inside = p.x >= picture.minX && p.x < picture.maxX && p.y >= picture.minY && p.y < picture.maxY
        return (x, y, inside)
    }

    /// The window's content size, in points, for the frame at `frame`: a whole multiple of it (in device pixels, at
    /// `backing` device pixels a point; with `crt`, with the monitor around it), the smallest at least as big as
    /// `preferred` gives (the content size the person last set, or the window's first), or the largest below it that
    /// fits `room` (the content the screen has room for). Nil when not even 1x fits: the window is left as it is.
    public static func windowFit(preferred: CGSize, frame: (width: Int, height: Int), backing: CGFloat, room: CGSize,
                                 crt: Bool) -> CGSize? {
        guard frame.width > 0, frame.height > 0, backing > 0 else { return nil }
        let pixels = CGSize(width: preferred.width * backing, height: preferred.height * backing)
        let now = layout(view: pixels, frame: frame, scaling: .stretch, crt: crt).scale
        let want = max(1, Int((now - 0.02).rounded(.up)))
        for k in stride(from: want, through: 1, by: -1) {
            let content = self.content(for: k, frame: frame, backing: backing, crt: crt)
            if content.width <= room.width + 1e-6, content.height <= room.height + 1e-6 { return content }
        }
        return nil
    }

    /// The smallest content, in points on whole device pixels, whose picture is the frame at `k` times.
    static func content(for k: Int, frame: (width: Int, height: Int), backing: CGFloat, crt: Bool) -> CGSize {
        let pw = CGFloat(frame.width * k), ph = CGFloat(frame.height * k)
        var px = CGSize(width: pw, height: ph)
        if crt {
            let glass = pw / pictureInGlass
            px = CGSize(width: (glass * (1 + 2 * caseSide)).rounded(.up),
                        height: (ph / pictureInGlass + glass * (caseTop + caseBottom)).rounded(.up))
            // A pixel more where the rounding leaves the picture a whole multiple short.
            while layout(view: px, frame: frame, scaling: .integer, crt: true).scale < CGFloat(k) {
                px.width += 1
                px.height += 1
            }
        }
        // In whole points (a window's size is): a device pixel over at most, which the picture's centring takes.
        return CGSize(width: (px.width / backing - 1e-6).rounded(.up), height: (px.height / backing - 1e-6).rounded(.up))
    }
}
