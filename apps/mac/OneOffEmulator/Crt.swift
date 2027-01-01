// Crt.swift — the screen through Metal: the CRT look, as the web page's monitor draws it, and the Sharp scaling
// (ooe-6502 issue 175). The web's monitor is apps/web/ui/src/styles/crt.css over crt/crt.ts's canvas; this draws the
// same parts with the same numbers, in one pass, in device pixels:
//
// - the case: the dark gradient (#2a2826 to #151413, top to bottom) filling the view, with its 1-point highlight at
//   the top (`inset 0 1px 0 #ffffff1a`);
// - the glass: black, its corners rounded 5% of its width by 7% of its height, with a 3-point rim of #050505 and a
//   2-point one of #333 outside it (`0 0 0 3px #050505, 0 0 0 5px #333`);
// - the picture in it, inset 4% (the overscan), placed by OOEKit's ScreenFit at a whole scale (Integer), shaded by
//   coverage (Sharp) or at a fraction (Stretch): never curved, never bloomed;
// - over the glass, in the page's order: the halo, an inset 80-point glow in the phosphor's halo colour; the
//   scanlines, a fixed 3-point pitch, 2 clear and 1 at #00000038, counted from the glass's top and not from the
//   machine's rows; the vignette, an ellipse 80% x 75%, clear to 55% and then linearly to #000c at its edge; and the
//   reflection, an ellipse 55% x 35% at 28% 10%, #ffffff10 fading linearly to clear at 70%. CSS gradients ramp
//   linearly between their stops, so these do (the app before 1.8 used smoothstep, a curve and a bloom).
//
// The glass's own inner shadow (`inset 0 0 30px #000`) is painted by the page under the canvas, on the glass's black,
// so it shows nothing there; it is left out here for that reason. The phosphor (Colour, P1, P3, P4) is crt.ts's
// drawVideo(): the luma, (77 R + 150 G + 29 B) / 256, times the phosphor's colour, in whole numbers.
//
// Without the look the same pass draws the picture alone on black: that is the Sharp scaling's path (Core Graphics
// can't shade by coverage); Integer and Stretch without the look stay the Core Graphics layer (ScreenView.swift).
// Each frame goes from the card's buffer into a texture and is drawn once; nothing is drawn between frames. The shader
// is compiled from source at run time, so the build needs no Metal toolchain. If Metal can't be had, the look stays
// off and says so.

import AppKit
import Metal
import OOEKit
import QuartzCore

enum Crt {
    /// Where the video card puts Apple II mode's 560 x 384 picture (crt.ts's APPLE_PICTURE), as a unit rectangle.
    static let applePicture = CGRect(x: 40.0 / 640, y: 48.0 / 480, width: 560.0 / 640, height: 384.0 / 480)

    static let source = """
    #include <metal_stdlib>
    using namespace metal;

    struct Out { float4 position [[position]]; };
    struct Look {
        float4 picture;   // device pixels from the view's top left: x, y, width, height
        float4 glass;
        float4 crop;      // the frame's part shown, as a unit rectangle
        float4 phosphor;  // a mono phosphor's colour, 0-255 (w: 1 for mono, 0 for the frame's colours)
        float4 halo;      // the halo's colour and alpha, 0-1
        float2 view;      // the drawable's size
        float2 frame;     // the texture's size
        float points;     // device pixels a point
        uint sharp;       // 1: shaded by coverage; 0: nearest
        uint crt;         // 1: the monitor
        uint pad;
    };

    vertex Out crt_vertex(uint id [[vertex_id]]) {
        const float2 corners[4] = { float2(-1, -1), float2(1, -1), float2(-1, 1), float2(1, 1) };
        Out o;
        o.position = float4(corners[id], 0, 1);
        return o;
    }

    // The normal distribution's CDF (a blur's edge), by erf's usual approximation (Abramowitz and Stegun 7.1.26).
    float phi(float x) {
        float z = fabs(x) / sqrt(2.0);
        float t = 1.0 / (1.0 + 0.3275911 * z);
        float e = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t - 0.284496736) * t + 0.254829592) * t * exp(-z * z);
        return 0.5 * (1.0 + (x < 0 ? -e : e));
    }

    // Outward distance from a rectangle with elliptical corners (rx, ry), in pixels; negative inside.
    float rounded_distance(float2 p, float4 r, float2 radius) {
        float2 middle = r.zw * 0.5;
        float2 q = fabs(p - (r.xy + middle)) - (middle - radius);
        if (q.x > 0 && q.y > 0) return (length(q / radius) - 1.0) * min(radius.x, radius.y);
        return max(q.x - radius.x, q.y - radius.y);
    }

    fragment float4 crt_fragment(Out in [[stage_in]], texture2d<float> frame [[texture(0)]], constant Look &k [[buffer(0)]]) {
        constexpr sampler nearest(filter::nearest, address::clamp_to_edge);
        constexpr sampler linear(filter::linear, address::clamp_to_edge);
        float2 p = in.position.xy;
        float3 colour = float3(0);

        // The picture: nearest, or each pixel shaded by how much of it each of the frame's pixels covers.
        if (p.x >= k.picture.x && p.y >= k.picture.y && p.x < k.picture.x + k.picture.z && p.y < k.picture.y + k.picture.w) {
            float2 texels = k.frame * k.crop.zw;                 // the frame's pixels across the picture
            float2 per = k.picture.zw / texels;                  // device pixels for each
            float2 at = k.frame * k.crop.xy;
            float2 t;
            if (k.sharp != 0 && all(per >= 1.0)) {
                // The pixel's square, in the frame's pixels: [a, a + 1 / per). Over an edge between two, the share
                // of each, by a linear sample between their centres.
                float2 a = (p - 0.5 - k.picture.xy) / per;
                float2 i = floor(a);
                float2 over = clamp((a + 1.0 / per - (i + 1.0)) * per, 0.0, 1.0);
                t = (at + i + 0.5 + over) / k.frame;
                colour = frame.sample(linear, t).rgb;
            } else {
                t = (at + (p - k.picture.xy) / per) / k.frame;
                colour = frame.sample(nearest, t).rgb;
            }
            if (k.phosphor.w > 0) {
                float3 c = round(colour * 255.0);
                float l = floor((77.0 * c.r + 150.0 * c.g + 29.0 * c.b) / 256.0);
                colour = floor(k.phosphor.rgb * l / 256.0) / 255.0;
            }
        }
        if (k.crt == 0) return float4(colour, 1);

        // Over the glass, in the page's order: the halo, the scanlines, the vignette, the reflection.
        float2 g = p - k.glass.xy;
        float2 size = k.glass.zw;
        float sigma = 40.0 * k.points;                            // an 80-point blur
        float bx = phi(g.x / sigma) - phi((g.x - size.x) / sigma);
        float by = phi(g.y / sigma) - phi((g.y - size.y) / sigma);
        float ha = k.halo.a * (1.0 - bx * by);
        colour = colour * (1.0 - ha) + k.halo.rgb * ha;

        float row = fmod(max(g.y, 0.0) / k.points, 3.0);          // a fixed 3-point pitch
        if (row >= 2.0) colour *= 1.0 - 56.0 / 255.0;

        float v = length((g - size * 0.5) / (size * float2(0.80, 0.75)));
        colour *= 1.0 - 0.8 * clamp((v - 0.55) / 0.45, 0.0, 1.0);

        float r = length((g - size * float2(0.28, 0.10)) / (size * float2(0.55, 0.35)));
        float ra = (16.0 / 255.0) * (1.0 - clamp(r / 0.7, 0.0, 1.0));
        colour = colour * (1.0 - ra) + ra;

        // The glass's rounded corners; outside them its rims, then the case.
        float d = rounded_distance(p, k.glass, size * float2(0.05, 0.07));
        float3 outside;
        float dp = d / k.points;
        if (dp < 3.0) outside = float3(5.0 / 255.0);
        else if (dp < 5.0) outside = float3(51.0 / 255.0);
        else {
            outside = mix(float3(42.0, 40.0, 38.0), float3(21.0, 20.0, 19.0), clamp(p.y / k.view.y, 0.0, 1.0)) / 255.0;
            if (p.y < k.points) outside = outside * (1.0 - 26.0 / 255.0) + 26.0 / 255.0;
        }
        float inside = clamp(0.5 - d, 0.0, 1.0);
        return float4(mix(outside, colour, inside), 1);
    }
    """
}

/// The screen's Metal side: a texture of the frame, and a layer over the whole view it is drawn into.
@MainActor
final class CrtRenderer {
    let layer = CAMetalLayer()
    private let queue: MTLCommandQueue
    private let pipeline: MTLRenderPipelineState
    private let device: MTLDevice
    /// The frame's size: 640 x 480, or the card's screen mode's (the OO-2's 800 x 600), made anew when it changes.
    private var texture: MTLTexture
    private var hasFrame = false
    /// Apple II mode: the IIe's picture cut from the frame.
    var apple = false
    /// Where the picture and the glass are, in the drawable's pixels (OOEKit's ScreenFit).
    var layout = ScreenFit.Layout(picture: .zero, glass: .zero, scale: 1)
    /// The monitor around the picture (the CRT look), or the picture alone on black (Sharp without it).
    var crt = true
    var sharp = false
    var phosphor = Phosphor.colour
    /// Device pixels a point.
    var points: CGFloat = 2

    struct Look {
        var picture: SIMD4<Float>
        var glass: SIMD4<Float>
        var crop: SIMD4<Float>
        var phosphor: SIMD4<Float>
        var halo: SIMD4<Float>
        var view: SIMD2<Float>
        var frame: SIMD2<Float>
        var points: Float
        var sharp: UInt32
        var crt: UInt32
        var pad: UInt32 = 0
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

    /// The card's frame (RGBA), `size` pixels, copied into the texture: a new one at a new size.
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

    /// No frame: the screen dark (the monitor still drawn, with the look).
    func clear() { hasFrame = false }

    /// Draw into the layer at its size now.
    func draw() {
        let size = layer.drawableSize
        guard size.width >= 1, size.height >= 1, let drawable = layer.nextDrawable(),
              let commands = queue.makeCommandBuffer() else { return }
        let pass = MTLRenderPassDescriptor()
        pass.colorAttachments[0].texture = drawable.texture
        pass.colorAttachments[0].loadAction = .clear
        pass.colorAttachments[0].clearColor = MTLClearColor(red: 0, green: 0, blue: 0, alpha: 1)
        pass.colorAttachments[0].storeAction = .store
        if hasFrame || crt, let encoder = commands.makeRenderCommandEncoder(descriptor: pass) {
            let crop = apple ? Crt.applePicture : CGRect(x: 0, y: 0, width: 1, height: 1)
            let v4 = { (r: CGRect) in SIMD4(Float(r.minX), Float(r.minY), Float(r.width), Float(r.height)) }
            let mono = phosphor.rgb.map { SIMD4(Float($0.r), Float($0.g), Float($0.b), 1) } ?? .zero
            let h = phosphor.halo
            // No frame: the picture's rect empty, so the glass is dark.
            var look = Look(picture: hasFrame ? v4(layout.picture) : .zero, glass: v4(layout.glass), crop: v4(crop),
                            phosphor: mono,
                            halo: SIMD4(Float(h.r), Float(h.g), Float(h.b), Float(h.a)) / 255,
                            view: SIMD2(Float(size.width), Float(size.height)),
                            frame: SIMD2(Float(texture.width), Float(texture.height)),
                            points: Float(points), sharp: sharp ? 1 : 0, crt: crt ? 1 : 0)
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
