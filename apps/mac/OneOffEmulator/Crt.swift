// Crt.swift — the CRT look: the video card's frame through Metal with a small shader, as the web page's monitor
// looks (apps/web/ui/src/styles/crt.css: scanlines, a vignette, the glass's rounded corners and reflection, the
// phosphor's glow). Off by default (View ▸ CRT Look, remembered); off, the screen is the Core Graphics layer it
// always was (ScreenView.swift), and none of this runs.
//
// Each new frame is copied from the card's buffer into a 640 x 480 texture (no CGImage in between), and one quad
// is drawn into a CAMetalLayer over the picture's rectangle: a slight barrel curve, the frame sampled nearest
// (the pixels stay square, as the page draws them), a soft bloom from a few linear taps around it, a dark line
// between each of the picture's rows (fading out when the window is too small to show them, so they never
// beat against the display's pixels), the page's vignette and reflection, and rounded corners. It draws only
// when a frame comes or the layer changes size, so an idle screen costs nothing.
//
// The shader is compiled from source when the look is first turned on (Metal's own compiler, in the OS), so the
// build needs no Metal toolchain. If Metal can't be had, the look stays off and says so.

import AppKit
import Metal
import OOEKit
import QuartzCore

enum Crt {
    static let defaultsKey = "crtLook"

    /// Off unless turned on before (or OOE_CRT says, for the UI tests and a measurement: "1" on, "0" off).
    static var startsOn: Bool {
        if let v = ProcessInfo.processInfo.environment["OOE_CRT"], !v.isEmpty { return v == "1" }
        return UserDefaults.standard.bool(forKey: defaultsKey)
    }

    /// Where the video card puts Apple II mode's 560 x 384 picture (crt.ts's APPLE_PICTURE), as a unit rectangle.
    static let applePicture = CGRect(x: 40.0 / 640, y: 48.0 / 480, width: 560.0 / 640, height: 384.0 / 480)

    static let source = """
    #include <metal_stdlib>
    using namespace metal;

    struct Out { float4 position [[position]]; float2 uv; };
    struct Look { float4 crop; float2 size; float curve; float pad; };

    vertex Out crt_vertex(uint id [[vertex_id]]) {
        const float2 corners[4] = { float2(-1, -1), float2(1, -1), float2(-1, 1), float2(1, 1) };
        Out o;
        o.position = float4(corners[id], 0, 1);
        o.uv = float2((corners[id].x + 1) * 0.5, 1 - (corners[id].y + 1) * 0.5);
        return o;
    }

    fragment float4 crt_fragment(Out in [[stage_in]], texture2d<float> frame [[texture(0)]], constant Look &look [[buffer(0)]]) {
        constexpr sampler nearest(filter::nearest, address::clamp_to_edge);
        constexpr sampler soft(filter::linear, address::clamp_to_edge);
        // The glass's curve: a slight barrel, the edges bent in.
        float2 c = in.uv * 2 - 1;
        c *= 1 + look.curve * float2(c.y * c.y, c.x * c.x);
        float2 uv = (c + 1) * 0.5;
        // Rounded corners (the page's glass, 5% / 7%), black past them and past the curve.
        float2 q = abs(uv - 0.5) - (0.5 - float2(0.05, 0.07));
        float corner = length(max(q / float2(0.05, 0.07), 0.0));
        if (any(uv < 0) || any(uv > 1) || corner > 1) return float4(0, 0, 0, 1);

        float2 t = look.crop.xy + uv * look.crop.zw;
        float3 colour = frame.sample(nearest, t).rgb;
        // Bloom: the phosphor's glow, a soft average of the neighbourhood added back.
        float2 px = 1.0 / float2(frame.get_width(), frame.get_height());
        float3 glow = 0;
        for (int i = -2; i <= 2; i++)
            for (int j = -2; j <= 2; j++)
                glow += frame.sample(soft, t + float2(i, j) * px * 1.6).rgb;
        colour += glow / 25 * 0.30;

        // Scanlines: a dark line at the foot of each of the picture's rows, as the page's 2 px on, 1 px off;
        // faded out below two device pixels a row, where they would beat against the display's.
        float rows = frame.get_height() * look.crop.w;
        float perRow = look.size.y / rows;
        float strength = clamp(perRow - 1.5, 0.0, 1.0) * 0.24;
        float f = fract(uv.y * rows);
        colour *= 1 - strength * smoothstep(0.55, 0.9, f);

        // The vignette (the page's ellipse 80% x 75%, clear to 55%, then darkening) and the glass's reflection.
        float d = length(c / float2(1.6, 1.5));
        colour *= 1 - 0.8 * smoothstep(0.55, 1.0, d);
        float r = length((uv - float2(0.28, 0.10)) / float2(0.55, 0.35));
        colour += 0.063 * (1 - smoothstep(0.0, 0.7, r));
        // A soft edge at the corners.
        colour *= 1 - smoothstep(0.85, 1.0, corner);
        return float4(colour, 1);
    }
    """
}

/// The look's Metal side: a texture of the frame, and a layer it is drawn into.
@MainActor
final class CrtRenderer {
    let layer = CAMetalLayer()
    private let queue: MTLCommandQueue
    private let pipeline: MTLRenderPipelineState
    private let device: MTLDevice
    /// The frame's size: 640 x 480, or the card's screen mode's (the OO-2's 800 x 600), made anew when it changes.
    private var texture: MTLTexture
    private var hasFrame = false
    /// The Apple II picture's crop, or the whole frame.
    var apple = false

    struct Look {
        var crop: SIMD4<Float>
        var size: SIMD2<Float>
        var curve: Float
        var pad: Float = 0
    }

    init() throws {
        guard let device = MTLCreateSystemDefaultDevice(), let queue = device.makeCommandQueue() else {
            throw MachineError.failed("this Mac has no Metal device")
        }
        let library = try device.makeLibrary(source: Crt.source, options: nil)
        let describe = MTLRenderPipelineDescriptor()
        describe.vertexFunction = library.makeFunction(name: "crt_vertex")
        describe.fragmentFunction = library.makeFunction(name: "crt_fragment")
        describe.colorAttachments[0].pixelFormat = .bgra8Unorm
        pipeline = try device.makeRenderPipelineState(descriptor: describe)
        guard let texture = Self.texture(device, Machine.videoWidth, Machine.videoHeight) else {
            throw MachineError.failed("no texture for the screen")
        }
        self.device = device
        self.queue = queue
        self.texture = texture
        layer.device = device
        layer.pixelFormat = .bgra8Unorm
        layer.colorspace = CGColorSpace(name: CGColorSpace.sRGB)
        layer.framebufferOnly = true
        layer.isOpaque = true
        layer.backgroundColor = NSColor.black.cgColor
        layer.actions = ["contents": NSNull(), "bounds": NSNull(), "position": NSNull()]
    }

    private static func texture(_ device: MTLDevice, _ width: Int, _ height: Int) -> MTLTexture? {
        let t = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .rgba8Unorm, width: width, height: height,
                                                         mipmapped: false)
        t.usage = .shaderRead
        return device.makeTexture(descriptor: t)
    }

    /// The card's frame (RGBA), `size` pixels, copied into the texture: a new one at a new size, which the look
    /// scales to the same picture (both of the card's sizes are 4:3).
    func upload(_ px: UnsafeBufferPointer<UInt8>, size: (width: Int, height: Int)) {
        guard let base = px.baseAddress, size.width > 0, size.height > 0, px.count >= size.width * size.height * 4
        else { return }
        if texture.width != size.width || texture.height != size.height {
            guard let t = Self.texture(device, size.width, size.height) else { return }
            texture = t
        }
        texture.replace(region: MTLRegionMake2D(0, 0, size.width, size.height), mipmapLevel: 0,
                        withBytes: base, bytesPerRow: size.width * 4)
        hasFrame = true
    }

    /// No frame: the screen dark.
    func clear() { hasFrame = false }

    /// Draw the look into the layer at its size now.
    func draw() {
        let size = layer.drawableSize
        guard size.width >= 1, size.height >= 1, let drawable = layer.nextDrawable(),
              let commands = queue.makeCommandBuffer() else { return }
        let pass = MTLRenderPassDescriptor()
        pass.colorAttachments[0].texture = drawable.texture
        pass.colorAttachments[0].loadAction = .clear
        pass.colorAttachments[0].clearColor = MTLClearColor(red: 0, green: 0, blue: 0, alpha: 1)
        pass.colorAttachments[0].storeAction = .store
        if hasFrame, let encoder = commands.makeRenderCommandEncoder(descriptor: pass) {
            let r = apple ? Crt.applePicture : CGRect(x: 0, y: 0, width: 1, height: 1)
            var look = Look(crop: SIMD4(Float(r.minX), Float(r.minY), Float(r.width), Float(r.height)),
                            size: SIMD2(Float(size.width), Float(size.height)), curve: 0.035)
            encoder.setRenderPipelineState(pipeline)
            encoder.setFragmentTexture(texture, index: 0)
            encoder.setFragmentBytes(&look, length: MemoryLayout<Look>.stride, index: 0)
            encoder.drawPrimitives(type: .triangleStrip, vertexStart: 0, vertexCount: 4)
            encoder.endEncoding()
        } else {
            commands.makeRenderCommandEncoder(descriptor: pass)?.endEncoding()
        }
        commands.present(drawable)
        commands.commit()
    }
}
