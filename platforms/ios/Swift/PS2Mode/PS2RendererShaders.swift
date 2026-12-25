// PS2RendererShaders.swift — the PS2 menu's GS drawing as Metal shaders
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
enum PS2RendererShaders {
    /// Colours arrive with 128 = 1.0, so a vertex colour above 128 brightens, as GS MODULATE does.
    /// `mode` is PS2Renderer.Source. The GS works in whole steps, each product cut down rather than
    /// rounded; kept fractional, the faint edge of every glow stays on as a pale haze.
    static let source = """
    #include <metal_stdlib>
    using namespace metal;

    struct Vertex {
        packed_float4 position; // frame pixels, the depth buffer's z, and the eye depth for uv in perspective
        packed_float2 uv;
        packed_float4 colour;
    };

    struct Uniforms {
        float4 frame; // left, top, width and height, in frame pixels
        int mode;
    };

    struct Varying {
        float4 position [[position]];
        float2 uv;
        float4 colour;
    };

    vertex Varying ps2_vertex(uint id [[vertex_id]],
                              const device Vertex *vertices [[buffer(0)]],
                              constant Uniforms &u [[buffer(1)]]) {
        Vertex in = vertices[id];
        float4 at = float4(in.position);
        float2 p = (at.xy - u.frame.xy) / u.frame.zw * 2.0 - 1.0;
        Varying out;
        out.position = float4(p.x, -p.y, at.z, 1.0) * at.w;
        out.uv = float2(in.uv);
        out.colour = float4(in.colour);
        return out;
    }

    fragment float4 ps2_fragment(Varying in [[stage_in]],
                                 constant Uniforms &u [[buffer(1)]],
                                 texture2d<float> tex [[texture(0)]],
                                 sampler smp [[sampler(0)]]) {
        // Untextured, the GS writes the vertex colour as it is: 255 is full there, so 128 is half.
        if (u.mode == 0)
            return clamp(float4(in.colour.rgb * 0.5, in.colour.a), 0.0, 1.0);
        // What the dim blend takes away: 124/256 of a step, which rounding then takes to the step below.
        if (u.mode == 1)
            return float4(float3(124.0 / 65280.0), clamp(in.colour.a, 0.0, 1.0));
        float4 t = tex.sample(smp, in.uv);
        // Texel x vertex colour in whole steps.
        if (u.mode == 3)
            return float4(clamp(floor(floor(t.rgb * 255.0 + 0.05) * floor(in.colour.rgb * 128.0 + 0.5) / 128.0) / 255.0, 0.0, 1.0),
                          clamp(t.a * in.colour.a, 0.0, 1.0));
        // The same, times the texel's alpha (the GS sees half of what is stored) and the vertex's.
        if (u.mode == 4) {
            float4 c = floor(in.colour * 128.0 + 0.5);
            float3 cs = min(floor(floor(t.rgb * 255.0 + 0.05) * c.rgb / 128.0), float3(255.0));
            float as = floor(floor(t.a * 127.5 + 0.05) * c.a / 128.0);
            return float4(floor(cs * as / 128.0) / 255.0, 1.0);
        }
        // Colour for a blend by the destination's alpha, which is on the console's scale.
        if (u.mode == 5)
            return float4(clamp(t.rgb * in.colour.rgb * (255.0 / 128.0), 0.0, 1.0), 1.0);
        // A 24-bit texture: no alpha of its own, so the GS gives it one, none where it is black.
        if (u.mode == 6)
            t.a = any(t.rgb > 0.0) ? 127.0 / 128.0 : 0.0;
        return clamp(t * in.colour, 0.0, 1.0);
    }
    """
}
#endif
