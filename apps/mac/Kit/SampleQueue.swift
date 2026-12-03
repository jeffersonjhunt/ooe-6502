// SampleQueue.swift — OOEKit: the sound's queue between the frame loop and the audio thread, as the web
// page's (apps/web/ui/src/audio/sample-queue.ts).
//
// The machine's samples come in a frame's worth at a time on the main thread; AVAudioEngine's render block
// takes them a buffer at a time on its own. The two run on different clocks, so the queue is the slack
// between them: it starts playing once it holds 60 ms, plays silence and waits for 60 ms again if it runs
// dry (rather than stutter), and drops the oldest down to 100 ms if it holds more than 250 ms (the machine
// ran ahead, at Max or after a stall), so the sound never lags the machine by more than that.

import Foundation

public final class SampleQueue: @unchecked Sendable { // every field behind `lock`
    private let lock = NSLock()
    private var samples: [Float] = [] // left and right interleaved
    private var head = 0              // samples already played from the front
    private var primed = false
    public let start: Int, most: Int, target: Int // in frames (pairs)

    public init(rate: Double) {
        start = Int((rate * 0.06).rounded())
        most = Int((rate * 0.25).rounded())
        target = Int((rate * 0.1).rounded())
    }

    /// Frames waiting.
    public var queued: Int { lock.withLock { (samples.count - head) / 2 } }

    /// A block of interleaved samples from the machine.
    public func push(_ block: [Float]) {
        lock.withLock {
            samples.append(contentsOf: block)
            let frames = (samples.count - head) / 2
            if frames > most { head += 2 * (frames - target) }
            if head > 65_536 { // keep the array from growing without end
                samples.removeFirst(head)
                head = 0
            }
        }
    }

    /// Fill `left` and `right` (`frames` each) from the queue, silence where it has none.
    public func pull(left: UnsafeMutablePointer<Float>, right: UnsafeMutablePointer<Float>, frames: Int) {
        lock.withLock {
            var have = (samples.count - head) / 2
            if !primed && have >= start { primed = true }
            if !primed { have = 0 }
            let n = min(have, frames)
            for i in 0..<n {
                left[i] = samples[head + 2 * i]
                right[i] = samples[head + 2 * i + 1]
            }
            head += 2 * n
            if n < frames {
                for i in n..<frames {
                    left[i] = 0
                    right[i] = 0
                }
                if primed && n < frames { primed = false } // ran dry: wait for `start` again
            }
        }
    }

    public func clear() {
        lock.withLock {
            samples.removeAll(keepingCapacity: true)
            head = 0
            primed = false
        }
    }
}
