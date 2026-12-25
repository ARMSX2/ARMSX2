// PS2Renderer.swift — draws the PS2 menu in the GS's own terms with Metal
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Metal
import simd

/// A 640x448 frame (the console's, at frame height), colours on the GS scale where 128 is full, and
/// the GS blend modes the menu uses. Everything is batched as triangles; `flush` draws the batch with
/// one texture and one blend.
///
/// The frame can be wider or taller than the console's: the 640x448 the BIOS composes stays in the
/// middle and the scene goes on to the screen's edges. Render targets are `scale` times the console's
/// resolution; lines keep the console's width, as an upscaling emulator draws them.
@MainActor
final class PS2Renderer {
    enum Blend: CaseIterable {
        case opaque, alpha
        /// Colour x a fixed alpha, added.
        case addFixed
        /// Colour x the texel's and the vertex's alpha, added in whole steps.
        case addGS
        /// Writes only the destination's alpha, from the texture's.
        case mask
        /// Colour x the destination's alpha on the console's scale, added.
        case addDestination
        /// An antialiased line as the GS blends it: its colour added whole.
        case addCover
        /// The destination darkened by the vertex's alpha, cut down to a whole step.
        case dim
        /// Colour x its alpha, added to the destination or taken from it.
        case add, subtract
        /// The source and the destination mixed by a fixed alpha.
        case mixFixed
    }

    /// The GS's depth test: nearer is greater, and what passes is written.
    enum Depth: CaseIterable {
        case off, always, nearer
    }

    /// What the fragment shader makes of the texel and the vertex colour.
    private enum Source: Int32 {
        case colour, dim, modulate, modulateWhole, glow, destination, solid
    }

    /// What becomes of a screen that is not 4:3.
    enum Shape: Int, CaseIterable {
        /// The scene goes on to every edge.
        case full
        /// It goes on to the sides only, with the BIOS's black strips under the top bar and the hints.
        case wide
        /// The console's own 4:3, black around it.
        case standard
    }

    struct Image {
        fileprivate let texture: MTLTexture
        fileprivate let repeats: Bool
    }

    /// An offscreen colour target covering the whole frame, sampled linearly.
    struct Target {
        let texture: MTLTexture
        var image: Image { Image(texture: texture, repeats: false) }
    }

    private struct Vertex {
        var x, y, z, depth, u, v, r, g, b, a: Float
    }

    private struct Uniforms {
        var frame: SIMD4<Float>
        var mode: Int32
    }

    static let pixelFormat = MTLPixelFormat.bgra8Unorm
    private static let vertexCapacity = 131_072
    private static let framesInFlight = 3

    let device: MTLDevice
    let queue: MTLCommandQueue
    /// Without and with a depth buffer, which Metal sets per pipeline.
    private let pipelines, depthPipelines: [Blend: MTLRenderPipelineState]
    private let depthStates: [Depth: MTLDepthStencilState]
    private var depthTexture: MTLTexture?
    private var hasDepth = false
    /// The part of the bound texture that is drawn into, in pixels.
    private var bound = (from: SIMD2<Float>.zero, size: SIMD2<Float>.zero)
    private let clamping: MTLSamplerState, repeating: MTLSamplerState
    private let vertexBuffers: [MTLBuffer]
    private let available = DispatchSemaphore(value: framesInFlight)
    private var bufferIndex = 0
    private var batchStart = 0, count = 0
    private var commands: MTLCommandBuffer?
    private var encoder: MTLRenderCommandEncoder?

    /// The frame in frame pixels: 640x448 for 4:3, wider or taller for another screen.
    private(set) var width: Float = 640, height: Float = 448
    /// Where the frame goes on the screen, in pixels.
    private var screen = SIMD2<Float>.one, box = (from: SIMD2<Float>.zero, size: SIMD2<Float>.one)
    private(set) var shape = Shape.full
    private(set) var scale: Float = 1
    /// Where the frame starts (negative when it is wider or taller than the console's).
    var left: Float { (640 - width) / 2 }
    var top: Float { (448 - height) / 2 }
    /// The render targets' rows to the frame's: a field, half of them, as the console draws.
    var fieldHeight: Float { height / 2 }

    init?(device: MTLDevice) {
        guard let queue = device.makeCommandQueue(),
              let library = try? device.makeLibrary(source: PS2RendererShaders.source, options: nil) else { return nil }
        self.device = device
        self.queue = queue
        let descriptor = MTLRenderPipelineDescriptor()
        descriptor.vertexFunction = library.makeFunction(name: "ps2_vertex")
        descriptor.fragmentFunction = library.makeFunction(name: "ps2_fragment")
        var pipelines: [Blend: MTLRenderPipelineState] = [:], depthPipelines = pipelines
        for blend in Blend.allCases {
            let colour = descriptor.colorAttachments[0]!
            colour.pixelFormat = Self.pixelFormat
            colour.writeMask = blend == .mask ? .alpha : .all
            colour.isBlendingEnabled = blend != .opaque && blend != .mask
            colour.rgbBlendOperation = blend == .dim || blend == .subtract ? .reverseSubtract : .add
            (colour.sourceRGBBlendFactor, colour.destinationRGBBlendFactor) = switch blend {
            case .alpha: (.sourceAlpha, .oneMinusSourceAlpha)
            case .addFixed: (.blendAlpha, .one)
            case .addDestination: (.destinationAlpha, .one)
            case .dim: (.one, .oneMinusSourceAlpha)
            case .add, .subtract: (.sourceAlpha, .one)
            case .mixFixed: (.blendAlpha, .oneMinusBlendAlpha)
            default: (.one, .one)
            }
            // The GS writes the source's alpha whatever the blend.
            (colour.sourceAlphaBlendFactor, colour.destinationAlphaBlendFactor) = (.one, .zero)
            descriptor.depthAttachmentPixelFormat = .invalid
            guard let pipeline = try? device.makeRenderPipelineState(descriptor: descriptor) else { return nil }
            pipelines[blend] = pipeline
            descriptor.depthAttachmentPixelFormat = .depth32Float
            // Only a screen has depth, and the view may show what is behind it: what it covers adds up.
            if blend == .alpha { colour.destinationAlphaBlendFactor = .oneMinusSourceAlpha }
            if blend == .add { (colour.sourceAlphaBlendFactor, colour.destinationAlphaBlendFactor) = (.zero, .one) }
            guard let pipeline = try? device.makeRenderPipelineState(descriptor: descriptor) else { return nil }
            depthPipelines[blend] = pipeline
        }
        (self.pipelines, self.depthPipelines) = (pipelines, depthPipelines)
        var depthStates: [Depth: MTLDepthStencilState] = [:]
        for depth in Depth.allCases {
            let state = MTLDepthStencilDescriptor()
            state.depthCompareFunction = depth == .nearer ? .greater : .always
            state.isDepthWriteEnabled = depth != .off
            depthStates[depth] = device.makeDepthStencilState(descriptor: state)
        }
        self.depthStates = depthStates
        func sampler(_ mode: MTLSamplerAddressMode) -> MTLSamplerState? {
            let descriptor = MTLSamplerDescriptor()
            (descriptor.minFilter, descriptor.magFilter, descriptor.mipFilter) = (.linear, .linear, .linear)
            (descriptor.sAddressMode, descriptor.tAddressMode) = (mode, mode)
            return device.makeSamplerState(descriptor: descriptor)
        }
        let buffers = (0..<Self.framesInFlight).compactMap { _ in
            device.makeBuffer(length: Self.vertexCapacity * MemoryLayout<Vertex>.stride, options: .storageModeShared)
        }
        guard let clamping = sampler(.clampToEdge), let repeating = sampler(.repeat),
              buffers.count == Self.framesInFlight else { return nil }
        (self.clamping, self.repeating, vertexBuffers) = (clamping, repeating, buffers)
    }

    /// Sets the frame for a screen of `size` pixels and the targets' scale. A frame row is 480/448 as
    /// tall as a frame pixel is wide, as the console's 448 rows fill a 4:3 picture; a taller frame
    /// keeps whole, even rows, so a field is whole too.
    func setFrame(_ screen: SIMD2<Float>, scale: Float, shape: Shape = .full) {
        var size = screen
        if shape != .full { size.y = min(size.y, (size.x * 3 / 4).rounded()) }
        if shape == .standard { size.x = min(size.x, (size.y * 4 / 3).rounded()) }
        width = max(640, 480 * size.x / size.y)
        height = shape == .full ? max(448, 2 * (448 * 4 * size.y / (3 * size.x) / 2).rounded()) : 448
        box = (((screen - size) / 2).rounded(.down), size)
        (self.screen, self.scale, self.shape) = (screen, scale, shape)
    }

    /// A share of the screen across and down, in the frame's pixels: how far, and where.
    func frameSize(_ share: SIMD2<Float>) -> SIMD2<Float> { share * screen / box.size * SIMD2(width, height) }
    func framePoint(_ share: SIMD2<Float>) -> SIMD2<Float> { frameSize(share - box.from / screen) + SIMD2(left, top) }

    // MARK: Textures

    /// Uploads an image; `repeats` tiles it (the fog), else edges clamp; `mipmapped` for a texture the
    /// console samples trilinear as it recedes. Nil for a size no texture of the menu's has.
    func image(_ source: PS2Texture?, repeats: Bool = false, mipmapped: Bool = false) -> Image? {
        guard let source, (1...4_096).contains(source.width), (1...4_096).contains(source.height) else { return nil }
        let descriptor = MTLTextureDescriptor.texture2DDescriptor(
            pixelFormat: .rgba8Unorm, width: source.width, height: source.height, mipmapped: mipmapped
        )
        guard let texture = device.makeTexture(descriptor: descriptor) else { return nil }
        texture.replace(region: MTLRegionMake2D(0, 0, source.width, source.height), mipmapLevel: 0,
                        withBytes: source.rgba, bytesPerRow: source.width * 4)
        if mipmapped, let commands = queue.makeCommandBuffer(), let blit = commands.makeBlitCommandEncoder() {
            blit.generateMipmaps(for: texture)
            blit.endEncoding()
            commands.commit()
        }
        return Image(texture: texture, repeats: repeats)
    }

    /// A texture made elsewhere, as it is.
    func image(_ texture: MTLTexture) -> Image { Image(texture: texture, repeats: false) }

    func target(width: Int, height: Int) -> Target? {
        let descriptor = MTLTextureDescriptor.texture2DDescriptor(
            pixelFormat: Self.pixelFormat, width: max(width, 1), height: max(height, 1), mipmapped: false
        )
        descriptor.usage = [.renderTarget, .shaderRead]
        descriptor.storageMode = .private
        return device.makeTexture(descriptor: descriptor).map { Target(texture: $0) }
    }

    // MARK: Frames

    /// Starts a frame; `commit` ends it. False when the GPU takes no more work.
    func begin() -> Bool {
        available.wait()
        guard let commands = queue.makeCommandBuffer() else {
            available.signal()
            return false
        }
        self.commands = commands
        bufferIndex = (bufferIndex + 1) % Self.framesInFlight
        (batchStart, count) = (0, 0)
        return true
    }

    /// Draws onto the screen's `texture` from here on, where the frame goes on it.
    func bindScreen(_ texture: MTLTexture, clear: Bool = false, alpha: Double = 1, depth: Bool = false) {
        bind(texture, clear: clear, alpha: alpha, depth: depth)
        bound = box
        encoder?.setViewport(MTLViewport(originX: Double(box.from.x), originY: Double(box.from.y),
                                         width: Double(box.size.x), height: Double(box.size.y), znear: 0, zfar: 1))
        clip(nil)
    }

    /// Draws into `texture` from here on; with `depth`, against a depth buffer that starts empty.
    func bind(_ texture: MTLTexture, clear: Bool = false, alpha: Double = 1, depth: Bool = false) {
        encoder?.endEncoding()
        let pass = MTLRenderPassDescriptor()
        if depth, depthTexture?.width != texture.width || depthTexture?.height != texture.height {
            let descriptor = MTLTextureDescriptor.texture2DDescriptor(
                pixelFormat: .depth32Float, width: texture.width, height: texture.height, mipmapped: false
            )
            descriptor.usage = .renderTarget
            descriptor.storageMode = .private
            depthTexture = device.makeTexture(descriptor: descriptor)
        }
        hasDepth = depth && depthTexture != nil
        if hasDepth {
            pass.depthAttachment.texture = depthTexture
            (pass.depthAttachment.loadAction, pass.depthAttachment.storeAction) = (.clear, .dontCare)
            pass.depthAttachment.clearDepth = 0
        }
        bound = (.zero, [Float(texture.width), Float(texture.height)])
        pass.colorAttachments[0].texture = texture
        pass.colorAttachments[0].loadAction = clear ? .clear : .load
        pass.colorAttachments[0].clearColor = MTLClearColor(red: 0, green: 0, blue: 0, alpha: alpha)
        pass.colorAttachments[0].storeAction = .store
        encoder = commands?.makeRenderCommandEncoder(descriptor: pass)
        encoder?.setVertexBuffer(vertexBuffers[bufferIndex], offset: 0, index: 0)
    }

    /// Has something else draw in this frame's commands, before the next `bind`; false when it could not.
    func encode(_ work: (MTLCommandBuffer) -> Bool) -> Bool {
        encoder?.endEncoding()
        encoder = nil
        return commands.map(work) ?? false
    }

    /// Ends the frame and sends it off.
    func commit(presenting drawable: MTLDrawable? = nil) -> MTLCommandBuffer? {
        encoder?.endEncoding()
        encoder = nil
        defer { commands = nil }
        if let drawable { commands?.present(drawable) }
        commands?.addCompletedHandler { [available] _ in available.signal() }
        commands?.commit()
        return commands
    }

    /// Keeps what is drawn next between two rows of the frame; nil lifts it.
    func clip(_ rows: ClosedRange<Float>?) {
        let from = rows.map { min(max(($0.lowerBound - top) / height, 0), 1) } ?? 0
        let to = rows.map { min(max(($0.upperBound - top) / height, 0), 1) } ?? 1
        let y = Int(from * bound.size.y), end = Int(to * bound.size.y)
        encoder?.setScissorRect(MTLScissorRect(x: Int(bound.from.x), y: Int(bound.from.y) + y, width: Int(bound.size.x), height: max(end - y, 0)))
    }

    // MARK: The batch

    /// One vertex; colour on the GS scale (128 = full), uv 0...1, `depth` from the eye for a texture
    /// in perspective, `z` its place in the depth buffer (0...1, nearer is greater).
    func vertex(_ p: SIMD2<Float>, _ uv: SIMD2<Float>, _ c: SIMD4<Float>, depth: Float = 1, z: Float = 0.5) {
        guard count < Self.vertexCapacity else { return }
        let c = c / 128
        vertexBuffers[bufferIndex].contents().assumingMemoryBound(to: Vertex.self)[count] =
            Vertex(x: p.x, y: p.y, z: z, depth: depth, u: uv.x, v: uv.y, r: c.x, g: c.y, b: c.z, a: c.w)
        count += 1
    }

    /// An axis-aligned sprite, the whole texture across it.
    func sprite(_ p0: SIMD2<Float>, _ p1: SIMD2<Float>, _ c: SIMD4<Float>) {
        sprite(p0, p1, uv: .zero, .one, c)
    }

    func sprite(_ p0: SIMD2<Float>, _ p1: SIMD2<Float>, uv uv0: SIMD2<Float>, _ uv1: SIMD2<Float>, _ c: SIMD4<Float>) {
        for (x, y) in [(0, 0), (1, 0), (0, 1), (1, 0), (0, 1), (1, 1)] {
            vertex([x == 0 ? p0.x : p1.x, y == 0 ? p0.y : p1.y], [x == 0 ? uv0.x : uv1.x, y == 0 ? uv0.y : uv1.y], c)
        }
    }

    /// A sprite over the whole frame.
    func fill(_ c: SIMD4<Float>) {
        sprite([left, top], [left + width, top + height], c)
    }

    /// The BIOS's black strips under the top bar and the hints. A room that fills the screen runs on under them.
    func strips(to top: Float = 56) {
        guard shape != .full else { return }
        sprite([left, 0], [left + width, top], [0, 0, 0, 128])
        sprite([left, 392], [left + width, 448], [0, 0, 0, 128])
        flush(nil, .opaque)
    }

    /// A line as the GS draws one into a field, as a quad: a pixel across and a field row (two frame
    /// rows) deep, at any scale.
    func line(_ p0: SIMD2<Float>, _ p1: SIMD2<Float>, _ c0: SIMD4<Float>, _ c1: SIMD4<Float>) {
        let d = p1 - p0, length = simd_length(d)
        guard length >= 1e-3 else { return }
        let o = SIMD2(-d.y * 0.5, d.x) / length
        vertex(p0 + o, .zero, c0); vertex(p1 + o, .zero, c1); vertex(p0 - o, .zero, c0)
        vertex(p1 + o, .zero, c1); vertex(p0 - o, .zero, c0); vertex(p1 - o, .zero, c1)
    }

    /// Draws the batch with `image` (nil = flat colour) and `blend`; `fix` is the GS FIX of `addFixed`
    /// (0...128), `whole` cuts the texel's colour down to whole steps as the GS does, `solid` reads the
    /// texture without its alpha, as the GS reads 24-bit ones.
    func flush(_ image: Image?, _ blend: Blend, fix: Float = 128, whole: Bool = false, solid: Bool = false,
               depth: Depth = .off) {
        defer { batchStart = count }
        guard count > batchStart, let encoder, let pipeline = (hasDepth ? depthPipelines : pipelines)[blend] else { return }
        let source: Source = switch blend {
        case .dim: .dim
        case _ where image == nil: .colour
        case .addGS: .glow
        case .addDestination: .destination
        case _ where solid: .solid
        default: whole ? .modulateWhole : .modulate
        }
        var uniforms = Uniforms(frame: [left, top, width, height], mode: source.rawValue)
        encoder.setRenderPipelineState(pipeline)
        if hasDepth, let state = depthStates[depth] { encoder.setDepthStencilState(state) }
        encoder.setBlendColor(red: 0, green: 0, blue: 0, alpha: fix / 128)
        encoder.setVertexBytes(&uniforms, length: MemoryLayout<Uniforms>.stride, index: 1)
        encoder.setFragmentBytes(&uniforms, length: MemoryLayout<Uniforms>.stride, index: 1)
        encoder.setFragmentTexture(image?.texture, index: 0)
        encoder.setFragmentSamplerState(image?.repeats == true ? repeating : clamping, index: 0)
        encoder.drawPrimitives(type: .triangle, vertexStart: batchStart, vertexCount: count - batchStart)
    }

    /// Where a frame position lies in a full-frame target's texture.
    func targetUV(_ p: SIMD2<Float>) -> SIMD2<Float> {
        (p - SIMD2(left, top)) / SIMD2(width, height)
    }
}
#endif
