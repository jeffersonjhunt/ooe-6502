// Speed.swift — OOEKit: the speeds a machine offers, as the Speed menu and the toolbar's picker show them.
//
// Each machine says its own (the owner, 2026-12-07): its file's `speeds` line, through C API 0.6.0's ooe_speeds()
// (Machine.speeds), else the default, 1.02 MHz (the Apple II's), Native and Max. 1.79 and 3.58 MHz are gone. A pick
// the machine doesn't offer (kept from the machine before, or from 1.0's list) falls back to Native, which every
// machine offers (the loader refuses a `speeds` line without it).

import OOECore

public enum Speed: Hashable, Identifiable, Sendable {
    /// A fixed clock, in Hz.
    case clock(UInt32)
    /// The machine's own clock (its file's `clock cpu`).
    case native
    /// As fast as this Mac can.
    case max

    public var id: Self { self }

    /// An ooe_speeds() entry: OOE_SPEED_NATIVE, OOE_SPEED_MAX, or a clock in Hz.
    public init(entry: UInt32) {
        switch entry {
        case UInt32(OOE_SPEED_NATIVE): self = .native
        case UInt32(OOE_SPEED_MAX): self = .max
        default: self = .clock(entry)
        }
    }

    /// The clock in Hz; nil for the machine's own (native) or flat out (max).
    public var hz: UInt32? {
        if case .clock(let hz) = self { return hz }
        return nil
    }

    public var title: String {
        switch self {
        case .clock(let hz): return String(format: "%.2f MHz", Double(hz) / 1e6)
        case .native: return "Native"
        case .max: return "Max"
        }
    }

    /// The pick to keep on a machine offering `offered`: `kept` if it is among them, else Native.
    public static func pick(_ kept: Speed, from offered: [Speed]) -> Speed {
        offered.contains(kept) ? kept : .native
    }
}
