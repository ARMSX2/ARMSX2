// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSAlignedClass.h"
#include "GS/GSVector.h"
#include "GS/MultiISA.h"
#include "GS/Renderers/Common/GSVertexTrace.h"
#include "GS/Renderers/SW/GSTextureCacheSW.h"
#include "GS/Renderers/SW/GSVertexSW.h"

#include <memory>
#include <vector>

class GSRenderer;

// Per-renderer scratch for running a draw through the software scanline core. Each renderer that
// uses the path owns one.
//
// The rasterizer is type-erased on purpose: GSSingleRasterizer is declared inside
// MULTI_ISA_UNSHARED_START, and this header is included by translation units compiled ONCE in the
// x86 multi-ISA configuration. Only the multi-ISA implementation may name the concrete type.
struct GSSwPrimRenderState
{
	std::vector<GSVertexSW> vertex_buffer;
	std::unique_ptr<GSTextureCacheSW::Texture> texture[7 + 1];
	std::unique_ptr<GSVirtualAlignedClass<32>> rasterizer;

	/// One sprite of a palette block copy (or of a 32-bit texel copy), validated before any pixel is written.
	struct PaletteBlock
	{
		GSVector4i rect; ///< pixels written, already scissored
		s32 u, v; ///< 16.16 texel coordinate at the rect's top-left pixel
		u32 alpha; ///< the vertex alpha in bits 24-31 when the texture's alpha is not used, else 0
		int su = 1, sv = 1; ///< texels of the coordinate each pixel steps along each axis; 2 only for a 32-bit texel copy
	};
	std::vector<PaletteBlock> palette_blocks;

	/// The palette index of each texel a masked texel copy reads, in the order it writes them.
	std::vector<u8> texel_scratch;

	/// The covered rectangle of an 8- or 4-bit texture, unswizzled, that GatherIndices() reads the indices from.
	std::vector<u8> texel_linear;

	/// Per sprite of palette_blocks, where GatherIndices() left its indices: the first row and the distance between
	/// rows. Either a rectangle of texel_linear (a sprite whose coordinates do not wrap) or rows of texel_scratch.
	struct TexelRows
	{
		const u8* first;
		int stride;
	};
	std::vector<TexelRows> texel_rows;

	/// The covered rectangle of a 32-bit texture, unswizzled, that the 32-bit texel copy reads its rows from.
	std::vector<u32> texel_linear32;

	/// When false every draw goes through the rasterizer, including the ones the palette block copy
	/// and the masked texel copy would take. The copies are exact, so this changes no output; tests
	/// use it to run the reference.
	bool palette_block_copy = true;

	/// The last draw Run() took was drawn by one of the copies rather than the rasterizer, so it marked the
	/// frame's pages alone and not the depth buffer's. The burst memo replays the marks from it.
	bool last_draw_copied = false;
	/// ... and the copy was one of the two block copies (the 32-bit texel copy or the palette block copy), the
	/// cheapest the road has: the burst memo does not record what they draw (GSRendererHWBurstMemo.cpp).
	bool last_draw_block_copy = false;
	/// ... and it was the palette block copy, which a copy run can continue (GSRendererHWCopyRuns.cpp).
	bool last_draw_palette_block_copy = false;
};

// The rectangle the scanline core walks and the caller accounts for in guest memory. One
// definition, computed by the caller and passed in, so decisions made before the draw match what
// the core writes; two versions would disagree on a pixel at a page boundary.
//
// Triangles and sprites cover pixels inside floor(min) to ceil(max). Points and lines light the pixel
// nearest each point they pass (GSRasterizer rounds p + 0.5 down), so they reach from floor(min + 0.5)
// to floor(max + 0.5) inclusive: a horizontal line at y = 16 writes row 16, which ceil(max) would leave
// out. An antialiased line or triangle (AA1) also writes the pixel beside each one on its edge.
inline GSVector4i GSSwPrimRenderBBox(const GSVertexTrace& vt, const GSVector4i& scissor, bool aa1)
{
	GSVector4i bbox;
	if (vt.m_primclass == GS_POINT_CLASS || vt.m_primclass == GS_LINE_CLASS)
	{
		const GSVector4 half(0.5f);
		bbox = GSVector4i((vt.m_min.p + half).floor().xyxy((vt.m_max.p + half).floor() + GSVector4(1.0f)));
	}
	else
	{
		bbox = GSVector4i(vt.m_min.p.floor().xyxy(vt.m_max.p.ceil()));
	}

	if (aa1 && (vt.m_primclass == GS_LINE_CLASS || vt.m_primclass == GS_TRIANGLE_CLASS))
		bbox += GSVector4i(-1, -1, 1, 1);

	return bbox.rintersect(scissor);
}

MULTI_ISA_DEF(class GSSwPrimRenderFunctions;)

// Run the current draw through the software scanline core, writing native-resolution PS2 bytes
// into the renderer's GSLocalMemory. Returns false when the draw writes nothing (24-bit DATE, or
// neither colour nor depth survives the masks); the caller then owes no bookkeeping.
//
// Renderer-agnostic: reads only GSState. It does not report which bytes landed; the callers do
// that bookkeeping themselves.
MULTI_ISA_DEF(bool GSSwPrimRenderRun(GSRenderer& renderer, GSSwPrimRenderState& sw, const GSVector4i& bbox);)
