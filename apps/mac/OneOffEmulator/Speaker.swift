// Speaker.swift — the sound card's samples through AVAudioEngine, as the web page plays them through Web
// Audio (apps/web/ui/src/audio): the machine makes them at the output's own rate (ooe_set_audio_rate), the
// frame loop pushes each frame's into a SampleQueue, and a source node's render block pulls them on the audio
// thread, left and right into the output's two channels.

import AVFoundation
import OOEKit

@MainActor
final class Speaker {
    private let engine = AVAudioEngine()
    private var queue: SampleQueue?
    private var node: AVAudioSourceNode?

    /// Start the output and ask the machine for samples at its rate. Without an output device it stays quiet.
    func start(machine: Machine) {
        let rate = engine.outputNode.outputFormat(forBus: 0).sampleRate
        guard rate > 0, let format = AVAudioFormat(standardFormatWithSampleRate: rate, channels: 2) else { return }
        let queue = SampleQueue(rate: rate)
        let node = Self.sourceNode(format: format, queue: queue)
        engine.attach(node)
        engine.connect(node, to: engine.mainMixerNode, format: format)
        do {
            try engine.start()
        } catch {
            return // no sound: the machine runs on without it
        }
        self.queue = queue
        self.node = node
        self.rate = UInt32(rate.rounded())
        machine.setAudioRate(self.rate)
    }

    /// The output's rate, once started (0: no sound).
    private(set) var rate: UInt32 = 0

    /// A machine opened since start(): asked for samples at the output's rate too.
    func attach(_ machine: Machine) {
        if rate > 0 { machine.setAudioRate(rate) }
    }

    /// The render block runs on the audio thread, so it is made outside the main actor and touches only the queue.
    nonisolated private static func sourceNode(format: AVAudioFormat, queue: SampleQueue) -> AVAudioSourceNode {
        AVAudioSourceNode(format: format) { _, _, frameCount, audioBufferList -> OSStatus in
            let buffers = UnsafeMutableAudioBufferListPointer(audioBufferList)
            guard buffers.count >= 2, let left = buffers[0].mData?.assumingMemoryBound(to: Float.self),
                  let right = buffers[1].mData?.assumingMemoryBound(to: Float.self) else { return noErr }
            queue.pull(left: left, right: right, frames: Int(frameCount))
            return noErr
        }
    }

    func feed(_ samples: [Float]) {
        if !samples.isEmpty { queue?.push(samples) }
    }

    func clear() { queue?.clear() }
}
