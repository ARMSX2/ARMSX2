// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/HashCombine.h"
#include "common/WindowInfo.h"
#include "GS/GS.h"
#include "GS/GSRegs.h" // GetAlphaTestPS speaks in ATST_* register values
#include "GS/Renderers/Common/GSDrawRoad.h"
#include "GS/Renderers/Common/GSFastList.h"
#include "GS/Renderers/Common/GSGPUProfile.h"
#include "GS/Renderers/Common/GSInterlaceModePolicy.h"
#include "GS/Renderers/Common/GSShaderEnums.h"
#include "GS/Renderers/Common/GSTexture.h"
#include "GS/Renderers/Common/GSVertex.h"
#include "GS/GSAlignedClass.h"
#include "GS/GSExtra.h"
#include <array>
#include <atomic>
#include <span>
#include <string>
#include <vector>

namespace GSDriverReport
{
	struct BackendReport;
}

enum class Filter
{
	Nearest = 0,
	Biln    = 1,
};

static inline constexpr Filter Nearest = Filter::Nearest;
static inline constexpr Filter Biln    = Filter::Biln;

static inline constexpr Filter BilnIf(bool biln)
{
	return biln ? Biln : Nearest;
}

struct GPUPipelineStatistics
{
	u64 vs_invocations;
	u64 ps_invocations;
};

enum class ShaderConvert
{
	COPY = 0,
	DEPTH_COPY,
	RGB5A1_TO_16_BITS,
	DATM_1,
	DATM_0,
	DATM_1_RTA_CORRECTION,
	DATM_0_RTA_CORRECTION,
	COLCLIP_INIT,
	COLCLIP_RESOLVE,
	RTA_CORRECTION,
	RTA_DECORRECTION,
	TRANSPARENCY_FILTER,
	DEPTH32_TO_16_BITS,
	DEPTH32_TO_32_BITS,
	DEPTH32_TO_RGBA8,
	DEPTH32_TO_RGB8,
	DEPTH16_TO_RGB5A1,
	RGBA8_TO_DEPTH32,
	RGBA8_TO_DEPTH24,
	RGBA8_TO_DEPTH16,
	RGB5A1_TO_DEPTH16,
	DEPTH32_TO_DEPTH24,
	PRIMID_TO_RGBA8,
	DOWNSAMPLE_COPY,
	RGBA_TO_8I,
	RGB5A1_TO_8I,
	CLUT_4,
	CLUT_8,
	YUV,
	Count
};

enum class PresentShader
{
	COPY = 0,
	SCANLINE,
	DIAGONAL_FILTER,
	TRIANGULAR_FILTER,
	COMPLEX_FILTER,
	LOTTES_FILTER,
	SUPERSAMPLE_4xRGSS,
	SUPERSAMPLE_AUTO,
	Count
};

enum class SetDATM : u8
{
	DATM0 = 0U,
	DATM1,
	DATM0_RTA_CORRECTION,
	DATM1_RTA_CORRECTION
};

enum class ShaderInterlace
{
	WEAVE = 0,
	BOB = 1,
	BLEND = 2,
	MAD_BUFFER = 3,
	MAD_RECONSTRUCT = 4,
	COMB = 5,
	Count
};

static inline constexpr bool HasVariableWriteMask(ShaderConvert shader)
{
	switch (shader)
	{
		case ShaderConvert::COPY:
		case ShaderConvert::RTA_CORRECTION:
			return true;
		default:
			return false;
	}
}

static inline constexpr bool HasColorOutput(ShaderConvert shader)
{
	switch (shader)
	{
		case ShaderConvert::COPY:
		case ShaderConvert::RTA_CORRECTION:
		case ShaderConvert::RTA_DECORRECTION:
		case ShaderConvert::TRANSPARENCY_FILTER:
		case ShaderConvert::DEPTH32_TO_RGBA8:
		case ShaderConvert::DEPTH32_TO_RGB8:
		case ShaderConvert::DEPTH16_TO_RGB5A1:
		case ShaderConvert::PRIMID_TO_RGBA8:
		case ShaderConvert::DOWNSAMPLE_COPY:
		case ShaderConvert::RGBA_TO_8I:
		case ShaderConvert::RGB5A1_TO_8I:
		case ShaderConvert::CLUT_4:
		case ShaderConvert::CLUT_8:
		case ShaderConvert::YUV:
		case ShaderConvert::COLCLIP_RESOLVE:
			return true;
		default:
			return false;
	}
}

static inline constexpr bool HasFloat32Output(ShaderConvert shader)
{
	switch (shader)
	{
		case ShaderConvert::RGBA8_TO_DEPTH32:
		case ShaderConvert::RGBA8_TO_DEPTH24:
		case ShaderConvert::RGBA8_TO_DEPTH16:
		case ShaderConvert::RGB5A1_TO_DEPTH16:
		case ShaderConvert::DEPTH_COPY:
		case ShaderConvert::DEPTH32_TO_DEPTH24:
			return true;
		default:
			return false;
	}
}

static inline constexpr bool HasFloat32Input(ShaderConvert shader)
{
	switch (shader)
	{
		case ShaderConvert::DEPTH_COPY:
		case ShaderConvert::DEPTH32_TO_16_BITS:
		case ShaderConvert::DEPTH32_TO_32_BITS:
		case ShaderConvert::DEPTH32_TO_RGBA8:
		case ShaderConvert::DEPTH32_TO_RGB8:
		case ShaderConvert::DEPTH16_TO_RGB5A1:
		case ShaderConvert::DEPTH32_TO_DEPTH24:
		case ShaderConvert::PRIMID_TO_RGBA8:
			return true;
		default:
			return false;
	}
}

static inline constexpr bool IsDATMConvertShader(ShaderConvert shader)
{
	switch (shader)
	{
		case ShaderConvert::DATM_0:
		case ShaderConvert::DATM_1:
		case ShaderConvert::DATM_0_RTA_CORRECTION:
		case ShaderConvert::DATM_1_RTA_CORRECTION:
			return true;
		default:
			return false;
	}
}

static inline constexpr bool HasStencilOutput(ShaderConvert shader)
{
	return IsDATMConvertShader(shader);
}

static inline constexpr int IntegerOutputBpp(ShaderConvert shader)
{
	switch (shader)
	{
		case ShaderConvert::DEPTH32_TO_32_BITS:
			return 32;
		case ShaderConvert::DEPTH32_TO_16_BITS:
		case ShaderConvert::RGB5A1_TO_16_BITS:
			return 16;
		default:
			return 0;
	}
}

static inline constexpr bool HasColorClipOutput(ShaderConvert shader)
{
	return (shader == ShaderConvert::COLCLIP_INIT);
}

static inline constexpr bool SupportsBilinear(ShaderConvert shader)
{
	switch (shader)
	{
		case ShaderConvert::RGBA8_TO_DEPTH32:
		case ShaderConvert::RGBA8_TO_DEPTH24:
		case ShaderConvert::RGBA8_TO_DEPTH16:
		case ShaderConvert::RGB5A1_TO_DEPTH16:
			return true;
		default:
			return false;
	}
}

static inline constexpr u32 ShaderConvertWriteMask(ShaderConvert shader)
{
	switch (shader)
	{
		case ShaderConvert::DEPTH32_TO_RGB8:
			return 0x7;
		default:
			return 0xf;
	}
}

static inline constexpr int GetShaderIndexForMask(ShaderConvert shader, int mask)
{
	pxAssert(HasVariableWriteMask(shader));
	int index = mask;
	if (shader == ShaderConvert::RTA_CORRECTION)
		index |= 1 << 4;
	return index;
}

static inline constexpr ShaderConvert SetDATMShader(SetDATM datm)
{
	switch (datm)
	{
	case SetDATM::DATM1_RTA_CORRECTION:
		return ShaderConvert::DATM_1_RTA_CORRECTION;
	case SetDATM::DATM0_RTA_CORRECTION:
		return ShaderConvert::DATM_0_RTA_CORRECTION;
	case SetDATM::DATM1:
		return ShaderConvert::DATM_1;
	case SetDATM::DATM0:
	default:
		return ShaderConvert::DATM_0;
	}
}

const char* ShaderEntryPoint(ShaderConvert value);
const char* ShaderEntryPoint(PresentShader value);
const char* ShaderConvertName(ShaderConvert shader);

class ShaderConvertSelector
{
	union
	{
		struct
		{
			u32 shader : 8; // Main shader
			u32 mask : 8; // Variable color mask
			u32 depth_out : 1; // Depth texture output
			u32 filter : 1; // Shader filter (HW filter is specified separately)
		};

		u32 key;
	} fields;

	static_assert(sizeof(fields) == 4);

public:
	constexpr ShaderConvertSelector(ShaderConvert shader = ShaderConvert::COPY, u8 mask = 0xf,
 		bool depth_out = false, Filter filter = Filter::Nearest)
		: fields {{ static_cast<u32>(shader) }}
	{
		*this = SetMask(mask).SetDepthOutput(depth_out).SetFilter(filter);
	}

	constexpr ShaderConvert Shader() const
	{
		return static_cast<ShaderConvert>(fields.shader);
	}

	constexpr u8 Mask() const
	{
		return fields.mask;
	}

	constexpr u8 DefaultMask() const
	{
		return ShaderConvertWriteMask(Shader());
	}

	constexpr Filter GetFilter() const
	{
		return static_cast<Filter>(fields.filter);
	}

	constexpr bool Biln() const
	{
		return GetFilter() == Filter::Biln;
	}

	constexpr bool Nearest() const
	{
		return GetFilter() == Filter::Nearest;
	}

	constexpr bool SupportsBilinear() const
	{
		return ::SupportsBilinear(Shader());
	}

	constexpr bool ColorOutput() const
	{
		return HasColorOutput(Shader());
	}

	constexpr bool DepthOutput() const
	{
		return fields.depth_out;
	}

	constexpr bool StencilOutput() const
	{
		return HasStencilOutput(Shader());
	}

	constexpr bool DATMConvertShader() const
	{
		return IsDATMConvertShader(Shader());
	}

	constexpr bool Float32Output() const
	{
		return HasFloat32Output(Shader());
	}

	constexpr bool Float32Input() const
	{
		return HasFloat32Input(Shader());
	}

	constexpr int IntegerOutputBpp() const
	{
		return ::IntegerOutputBpp(Shader());
	}

	constexpr bool VariableWriteMask() const
	{
		return HasVariableWriteMask(Shader());
	}

	constexpr bool ColorClipOutput() const
	{
		return HasColorClipOutput(Shader());
	}

	const char* Name() const
	{
		return ShaderConvertName(Shader());
	}

	const char* EntryPoint() const
	{
		return ShaderEntryPoint(Shader());
	}

	// Each of these returns the changed selector and leaves this one as it is.
	[[nodiscard]] constexpr ShaderConvertSelector SetShader(ShaderConvert shader = ShaderConvert::COPY) const
	{
		ShaderConvertSelector tmp = *this;
		tmp.fields.shader = static_cast<u32>(shader);
		return tmp;
	}

	[[nodiscard]] constexpr ShaderConvertSelector SetMask(u8 mask = 0xf) const
	{
		ShaderConvertSelector tmp = *this;
		tmp.fields.mask = VariableWriteMask() ? (mask & 0xf) : DefaultMask();
		return tmp;
	}

	[[nodiscard]] constexpr ShaderConvertSelector SetMask(bool wr, bool wg, bool wb, bool wa) const
	{
		return SetMask((wr ? 1 : 0) | (wg ? 2 : 0) | (wb ? 4 : 0) | (wa ? 8 : 0));
	}

	[[nodiscard]] constexpr ShaderConvertSelector SetDepthOutput(bool depth_out) const
	{
		ShaderConvertSelector tmp = *this;
		tmp.fields.depth_out = Float32Output() && depth_out;
		return tmp;
	}

	[[nodiscard]] constexpr ShaderConvertSelector SetFilter(Filter filter) const
	{
		ShaderConvertSelector tmp = *this;
		tmp.fields.filter = static_cast<u32>(SupportsBilinear() ? filter : Filter::Nearest);
		return tmp;
	}

	GSTexture::Format OutputFormat() const
	{
		if (DepthOutput())
			return GSTexture::Format::DepthStencil;
		else if (int bpp = IntegerOutputBpp())
			return bpp == 16 ? GSTexture::Format::UInt16 : GSTexture::Format::UInt32;
		else if (Float32Output())
			return GSTexture::Format::DepthColor;
		else if (ColorOutput())
			return GSTexture::Format::Color;
		else if (ColorClipOutput())
			return GSTexture::Format::ColorClip;
		else
			return GSTexture::Format::Invalid;
	}

private:
	// Helper variables for packing valid shaders into a contiguous range.
	static const std::span<const ShaderConvertSelector> SHADERS;
	static const std::array<u8, static_cast<u32>(ShaderConvert::Count) * 4> INDEX_REMAP;
	static const u32 NUM_REMAPPED_SHADERS;

public:
	static constexpr u32 NUM_VARIABLE_WRITE_MASK_SHADERS = 2;
	static const u32 NUM_TOTAL_SHADERS;

	u32 Index() const
	{
		if (VariableWriteMask() && !fields.depth_out && Nearest())
			return GetShaderIndexForMask(Shader(), fields.mask) + NUM_REMAPPED_SHADERS;
		u32 remapped = INDEX_REMAP[(fields.depth_out << 0) +
		                           (fields.filter    << 1) +
		                           (fields.shader    << 2)];
		pxAssert(remapped < NUM_REMAPPED_SHADERS);
		return remapped;
	}

	// Inverse of Index()
	static ShaderConvertSelector Get(u32 index)
	{
		return SHADERS[index];
	}
};

static inline ShaderConvertSelector GetConvertShader(GSTexture::Format src, GSTexture::Format dst,
	u32 src_bpp = 32, u32 dst_bpp = 32, u8 mask = 0xf, Filter linear = Nearest)
{
	ShaderConvert shader = static_cast<ShaderConvert>(-1);
	switch (src)
	{
		case GSTexture::Format::Color:
			switch (dst)
			{
				case GSTexture::Format::Color:
					pxAssert(src_bpp == dst_bpp);
					shader = ShaderConvert::COPY; // bpp is handled by mask
					break;
				case GSTexture::Format::DepthColor:
				case GSTexture::Format::DepthStencil:
					switch (dst_bpp)
					{
						case 32:
							shader = ShaderConvert::RGBA8_TO_DEPTH32;
							break;
						case 24:
							shader = ShaderConvert::RGBA8_TO_DEPTH24;
							break;
						case 16:
							pxAssert(src_bpp == 16 || src_bpp == 32);
							shader = src_bpp == 16 ? ShaderConvert::RGB5A1_TO_DEPTH16 :
							                         ShaderConvert::RGBA8_TO_DEPTH16;
							break;
						default:
							pxAssert(false);
							break;
					}
					break;
				default:
					pxAssert(false);
					break;
			}
			break;
		case GSTexture::Format::DepthColor:
		case GSTexture::Format::DepthStencil:
			switch (dst)
			{
				case GSTexture::Format::Color:
					switch (dst_bpp)
					{
						case 32:
							shader = ShaderConvert::DEPTH32_TO_RGBA8;
							break;
						case 24:
							shader = ShaderConvert::DEPTH32_TO_RGB8;
							break;
						case 16:
							pxAssert(src_bpp == 16);
							shader = ShaderConvert::DEPTH16_TO_RGB5A1;
							break;
						default:
							pxAssert(false);
							break;
					}
					break;
				case GSTexture::Format::DepthColor:
				case GSTexture::Format::DepthStencil:
					switch (dst_bpp)
					{
						case 32:
							pxAssert(src_bpp == 32);
							shader = ShaderConvert::DEPTH_COPY;
							break;
						case 24:
							pxAssert(src_bpp == 32);
							shader = ShaderConvert::DEPTH32_TO_DEPTH24;
							break;
						default:
							pxAssert(false);
							break;
					}
					break;
				default:
					pxAssert(false);
			}
			break;
		case GSTexture::Format::PrimID:
			pxAssert(dst == GSTexture::Format::Color);
			shader = ShaderConvert::PRIMID_TO_RGBA8;
			break;
		default:
			pxAssert(false);
			break;
	}

	return ShaderConvertSelector(shader, mask, dst == GSTexture::Format::DepthStencil, linear);
}

static inline ShaderConvertSelector GetConvertShader(const GSTexture* src, const GSTexture* dst, u32 src_bpp, u32 dst_bpp, u8 mask = 0xf)
{
	return GetConvertShader(src->GetFormat(), dst->GetFormat(), src_bpp, dst_bpp, mask);
}

static inline ShaderConvertSelector GetConvertShaderMask(GSTexture::Format src, GSTexture::Format dst,
	u32 src_bpp, u32 dst_bpp, bool red = true, bool green = true, bool blue = true, bool alpha = true)
{
	const u8 mask = (red ? 1 : 0) | (green ? 2 : 0) | (blue ? 4 : 0) | (alpha ? 8 : 0);
	return GetConvertShader(src, dst, src_bpp, dst_bpp, mask);
}

static inline ShaderConvertSelector GetConvertShaderMask(const GSTexture* src, const GSTexture* dst,
	u32 src_bpp, u32 dst_bpp, bool red = true, bool green = true, bool blue = true, bool alpha = true)
{
	return GetConvertShaderMask(src->GetFormat(), dst->GetFormat(), src_bpp, dst_bpp, red, green, blue, alpha);
}

// TFX pipeline key layout: begin. cmake/GSKeyLayoutId.cmake hashes what lies between these markers to name
// the recorded key lists (GSDeviceVK::SetGameIdentity): a change here means old keys describe other pipelines.
enum ChannelFetch
{
	ChannelFetch_NONE  = 0,
	ChannelFetch_RED   = 1,
	ChannelFetch_GREEN = 2,
	ChannelFetch_BLUE  = 3,
	ChannelFetch_ALPHA = 4,
	ChannelFetch_RGB   = 5,
	ChannelFetch_GXBY  = 6,
};

enum class HWBlendType
{
	SRC_ONE_DST_FACTOR      = 1, // Use the dest color as blend factor, Cs is set to 1.
	SRC_ALPHA_DST_FACTOR    = 2, // Use the dest color as blend factor, Cs is set to (Alpha - 1).
	SRC_DOUBLE              = 3, // Double source color.
	SRC_HALF_ONE_DST_FACTOR = 4, // Use the dest color as blend factor, Cs is set to 0.5, additionally divide As or Af by 2.
	SRC_INV_DST_BLEND_HALF  = 5, // Halve the alpha then double the final result.
	INV_SRC_DST_BLEND_HALF  = 6, // Halve the alpha then double the final result.

	BMIX1_ALPHA_HIGH_ONE    = 1, // Blend formula is replaced when alpha is higher than 1.
	BMIX1_SRC_HALF          = 2, // Impossible blend will always be wrong on hw, divide Cs by 2.
	BMIX2_OVERFLOW          = 3, // Blending Cs might overflow, try to compensate.
};
// TFX pipeline key layout: end.

struct alignas(16) DisplayConstantBuffer
{
	GSVector4 SourceRect; // +0,xyzw
	GSVector4 TargetRect; // +16,xyzw
	GSVector2 SourceSize; // +32,xy
	GSVector2 TargetSize; // +40,zw
	GSVector2 TargetResolution; // +48,xy
	GSVector2 RcpTargetResolution; // +56,zw
	GSVector2 SourceResolution; // +64,xy
	GSVector2 RcpSourceResolution; // +72,zw
	// +80

	// assumes that sRect is normalized
	void SetSource(const GSVector4& sRect, const GSVector2i& sSize)
	{
		SourceRect = sRect;
		SourceResolution = GSVector2(static_cast<float>(sSize.x), static_cast<float>(sSize.y));
		RcpSourceResolution = GSVector2(1.0f) / SourceResolution;
		SourceSize = GSVector2((sRect.z - sRect.x) * SourceResolution.x, (sRect.w - sRect.y) * SourceResolution.y);
	}
	void SetTarget(const GSVector4& dRect, const GSVector2i& dSize)
	{
		TargetRect = dRect;
		TargetResolution = GSVector2(static_cast<float>(dSize.x), static_cast<float>(dSize.y));
		RcpTargetResolution = GSVector2(1.0f) / TargetResolution;
		TargetSize = GSVector2(dRect.z - dRect.x, dRect.w - dRect.y);
	}
};
static_assert(sizeof(DisplayConstantBuffer) == 80, "DisplayConstantBuffer is correct size");

struct alignas(16) MergeConstantBuffer
{
	GSVector4 BGColor;
	u32 EMODA;
	u32 EMODC;
	u32 DOFFSET;
	float ScaleFactor;
};
static_assert(sizeof(MergeConstantBuffer) == 32, "MergeConstantBuffer is correct size");

struct alignas(16) InterlaceConstantBuffer
{
	GSVector4 ZrH; // (buffer index, 1 / ds.y, ds.y, MAD sensitivity)
	// In FFMD mode GSRenderer::Merge draws one of the two fields a native line lower than the other,
	// so the top rows of that field's merge were never written and the target is cleared under them
	// (two rows at 2x, one at 1x and at 1.5x). The weave and MAD buffering passes read the first row
	// that WAS drawn instead of the hole; without it the frame carries a black row at 2x and above.
	// (first undrawn device row, first drawn device row below it, unused, unused)
	// The comb pass uses zw instead: (unused, unused, device rows per native line, device row where
	// native line 0 starts).
	GSVector4 FieldPad;
};
static_assert(sizeof(InterlaceConstantBuffer) == 32, "InterlaceConstantBuffer is correct size");

enum HWBlendFlags
{
	// Flags to determine blending behavior
	BLEND_CD     = 0x1,    // Output is Cd, hw blend can handle it
	BLEND_HW1    = 0x2,    // Clear color blending (use directly the destination color as blending factor)
	BLEND_HW2    = 0x4,    // Clear color blending (use directly the destination color as blending factor)
	BLEND_HW3    = 0x8,    // Multiply Cs by (255/128) to compensate for wrong Ad/255 value, should be Ad/128
	BLEND_HW4    = 0x10,   // HW rendering is split in 2 passes
	BLEND_HW5    = 0x20,   // HW rendering is split in 2 passes
	BLEND_HW6    = 0x40,   // HW rendering is split in 2 passes
	BLEND_HW7    = 0x80,   // HW rendering is split in 2 passes
	BLEND_HW8    = 0x100,  // HW rendering is split in 2 passes
	BLEND_HW9    = 0x200,  // HW rendering is split in 2 passes
	BLEND_MIX1   = 0x400,  // Mix of hw and sw, do Cs*F or Cs*As in shader
	BLEND_MIX2   = 0x800,  // Mix of hw and sw, do Cs*(As + 1) or Cs*(F + 1) in shader
	BLEND_MIX3   = 0x1000, // Mix of hw and sw, do Cs*(1 - As) or Cs*(1 - F) in shader
	BLEND_ACCU   = 0x2000, // Allow to use a mix of SW and HW blending to keep the best of the 2 worlds
	BLEND_NO_REC = 0x4000, // Doesn't require sampling of the RT as a texture
	BLEND_A_MAX  = 0x8000, // Impossible blending uses coeff bigger than 1
};

// Determines the HW blend function for the video backend
struct HWBlend
{
	typedef u8 BlendOp; /*GSDevice::BlendOp*/
	typedef u8 BlendFactor; /*GSDevice::BlendFactor*/

	u16 flags;
	BlendOp op;
	BlendFactor src, dst;
};

/// What a backend keeps for one entry of the hardware renderer's state table, so that a draw of that state skips work
/// the backend would repeat. Opaque to the renderer, which zeroes it when the entry is made.
struct alignas(16) GSRowDeviceCache
{
	u8 bytes[48];
};

struct alignas(16) GSHWDrawConfig
{
	// TFX pipeline key layout: begin. cmake/GSKeyLayoutId.cmake hashes what lies between these markers to name
	// the recorded key lists (GSDeviceVK::SetGameIdentity): a change here means old keys describe other pipelines.
	enum class Topology: u8
	{
		Point,
		Line,
		Triangle,
	};
	using VSExpand = GSShader::VSExpand;
	using PS_ATST  = GSShader::PS_ATST;
	using PS_AFAIL = GSShader::PS_AFAIL;
	using PS_AA1   = GSShader::PS_AA1;
	using PS_ROV_DEPTH = GSShader::PS_ROV_DEPTH;
#pragma pack(push, 1)
	struct VSSelector
	{
		union
		{
			struct
			{
				u8 fst : 1;
				u8 tme : 1;
				u8 iip : 1;
				u8 point_size : 1;		///< Set when points need to be expanded without VS expanding.
				VSExpand expand : 3;
				u8 sprite_edge_clamp : 1; ///< ST carries each sprite's far-edge sample limit; see PSSelector::sprite_edge_clamp.
				u8 sprite_ramp : 1; ///< ST carries each sprite's ramp marks; see PSSelector::sprite_ramp.
			};
			u16 key;
		};
		VSSelector(): key(0) {}
		VSSelector(u16 k): key(k) {}

		/// Returns true if the fixed index buffer should be used.
		__fi bool UseFixedExpandIndexBuffer() const
		{
			return (expand == VSExpand::Point || expand == VSExpand::Sprite || expand == VSExpand::LineRule);
		}
		
		/// Return true if the index buffer should be bound as a vertex shader resource.
		__fi bool UseVSExpandIndexBuffer() const { return (expand == VSExpand::TriangleAA1); }
	};
	static_assert(sizeof(VSSelector) == 2, "VSSelector is two bytes");

	struct PSSelector
	{
		// Performance note: there are too many shader combinations
		// It might hurt the performance due to frequent toggling worse it could consume
		// a lots of memory.
		union
		{
			struct
			{
				// Format
				u32 aem_fmt   : 2;
				u32 pal_fmt   : 2;
				u32 dst_fmt   : 2; // 0 → 32-bit, 1 → 24-bit, 2 → 16-bit
				u32 depth_fmt : 2; // 0 → None, 1 → 32-bit, 2 → 16-bit, 3 → RGBA
				// Alpha extension/Correction
				u32 aem : 1;
				u32 fba : 1;
				// Fog
				u32 fog : 1;
				// Flat/goround shading
				u32 iip : 1;
				// Pixel test
				u32 date : 3;
				PS_ATST atst : 3;
				PS_AFAIL afail : 3;
				u32 ztst : 2;
				// Color sampling
				u32 fst : 1; // Investigate to do it on the VS
				u32 tfx : 3;
				u32 tcc : 1;
				u32 wms : 2;
				u32 wmt : 2;
				u32 adjs : 1;
				u32 adjt : 1;
				u32 ltf : 1;
				// Shuffle and fbmask effect
				u32 shuffle  : 1;
				u32 shuffle_same : 1;
				u32 real16src: 1;
				u32 process_ba : 2;
				u32 process_rg : 2;
				u32 shuffle_across : 1;
				u32 write_rg : 1;
				u32 fbmask   : 1;
				// Quantize the colour to integers on all four channels, the way the fbmask road
				// does on its way to merging the destination. Set on its own by a draw whose
				// framebuffer mask was dropped as a no-op, so the drop keeps the rounding the mask
				// used to impose without also keeping the destination read, the barrier or the
				// render-target clone. Deliberately absent from IsFeedbackLoopRT(): this reads
				// nothing.
				u32 quantize_color : 1;
				// Write the render target's known alpha bits into the alpha byte instead of
				// reading the target to merge them. Set on a draw whose alpha framebuffer mask
				// was proved to hold back bits the tracker knows for every pixel: the shader
				// produces the masked write's own answer out of SubstituteAlphaKeep and
				// SubstituteAlphaValue, so the mask, the destination read, the barrier and the
				// render-target clone all go. Deliberately absent from IsFeedbackLoopRT(): this
				// reads nothing either.
				u32 substitute_alpha : 1;

				// Blend and Colclip
				u32 blend_a        : 2;
				u32 blend_b        : 2;
				u32 blend_c        : 2;
				u32 blend_d        : 2;
				u32 fixed_one_a    : 1;
				u32 blend_hw       : 3; /*HWBlendType*/
				u32 a_masked       : 1;
				u32 colclip_hw     : 1; // colclip (COLCLAMP off) emulation through HQ textures
				u32 rta_correction : 1;
				u32 rta_source_correction : 1;
				u32 replacement_alpha_snap : 1; // pack texture alpha near 0x80 is 0x80; see GSReplacementAlphaSnap.h
				u32 colclip        : 1; // COLCLAMP off (color blend outputs wrap around 0-255)
				u32 blend_mix      : 2;
				u32 round_inv      : 1; // Blending will invert the value, so rounding needs to go the other way
				u32 pabe           : 1;
				u32 no_color       : 1; // disables color output entirely (depth only)
				u32 no_color1      : 1; // disables second color output (when unnecessary)
				u32 blend_factor_in_alpha : 1; // writes the blend factor to the first output's alpha instead of the second output (no dual-source blend)
				u32 af_in_src1     : 1; // writes the fixed blend factor (AFIX/128) to the second output, for a driver that ignores the blend constant

				// Others ways to fetch the texture
				u32 channel : 3;

				// Dithering
				u32 dither : 2;
				u32 dither_adjust : 1;

				// Depth writing
				u32 zclamp : 1;
				u32 zfloor : 1;

				// Hack
				u32 tcoffsethack : 1;
				u32 urban_chaos_hle : 1;
				u32 tales_of_abyss_hle : 1;
				u32 tex_is_fb : 1; // Jak Shadows
				u32 automatic_lod : 1;
				u32 manual_lod : 1;
				u32 point_sampler : 1;
				u32 region_rect : 1;

				// A sprite that minifies a GS-memory texture under a nearest sampler reads the
				// texel its NATIVE pixel would have read, not the one its own device sample point
				// lands on. See GSNativeTexelGridPolicy.h for the rule and the arithmetic; the
				// shader gets the per-axis step and the scale in NativeTexelGrid. Never set below
				// scale 1, so it adds no permutation at native.
				u32 native_texel_grid : 1;

				// Scan mask
				u32 scanmsk : 2;

				// AA1
				PS_AA1 aa1 : 2; // Pixel shader AA1 primitive. Must be used in conjunction with VS AA1 expand.
				u32 abe : 1; // Alpha blend enabled. Currently only used for emulating AA1/ABE interaction.

				// Anisotropic filtering
				u32 sw_aniso : 5;
				
				// ROVs
				u32 rov_color : 1;
				PS_ROV_DEPTH rov_depth : 2;

				// Alpha stencil counter drawn by the blend unit (GSFastStencilShadow.h): the shader
				// writes the per-triangle alpha step to both outputs instead of a colour, for a blend
				// of source DST_ALPHA and destination SRC1_ALPHA. Reads nothing.
				u32 stencil_counter : 1;

				// A sprite whose far edge the pixel-grid snap pushed out reads no further than its
				// last native pixel did. The limit rides in the vertex ST, which an FST sprite does
				// not otherwise use; see CorrectSpriteCoverageForUpscale.
				u32 sprite_edge_clamp : 1;

				// A texel-coordinate sprite expanded in the vertex shader lowers U/V by a sixteenth of a
				// texel past its first column/row on any axis that meets the console's ramp rule
				// (GSCoordinateWalk.h, GSSpriteRampBias). The vertex shader decides per sprite and leaves
				// the mark in ST; see GSRendererHW::SetupIA.
				u32 sprite_ramp : 1;

				// A line drawn as one quad (VSExpand::LineRule): the program lights only the pixels the
				// GS walk lights, and takes their colour, fog and AA1 coverage from the line's record
				// instead of the vertex colour (GSLineRuns::ConvertQuads). Discards.
				u32 line_rule : 1;

				// One-to-one depth shuffle. With region_rect, STRange.xy is a signed pixel offset.
				u32 depth_at_pixel : 1;
			};

			struct
			{
				u64 key_lo;
				u64 key_hi;
			};
		};
		__fi PSSelector() : key_lo(0), key_hi(0) {}

		__fi bool operator==(const PSSelector& rhs) const { return (key_lo == rhs.key_lo && key_hi == rhs.key_hi); }
		__fi bool operator!=(const PSSelector& rhs) const { return (key_lo != rhs.key_lo || key_hi != rhs.key_hi); }
		__fi bool operator<(const PSSelector& rhs) const { return (key_lo < rhs.key_lo || key_hi < rhs.key_hi); }

		__fi bool IsSWBlending() const
		{
			return blend_a || blend_b || blend_d;
		}

		__fi bool IsZTesting() const
		{
			return ztst == ZTST_GEQUAL || ztst == ZTST_GREATER;
		}

		__fi bool IsAlphaTesting() const
		{
			return atst != PS_ATST::NONE;
		}

		__fi bool IsFeedbackLoopRT() const
		{
			const u32 sw_blend_bits = blend_a | blend_b | blend_d;
			const bool sw_blend_needs_rt = (sw_blend_bits != 0 && ((sw_blend_bits | blend_c) & 1u)) || ((a_masked & blend_c) != 0);
			const bool afail_needs_rt = afail == PS_AFAIL::ZB_ONLY || afail == PS_AFAIL::RGB_ONLY || afail == PS_AFAIL::RGB_ONLY_SW_Z;
			return tex_is_fb || fbmask || (date >= 5) || sw_blend_needs_rt || afail_needs_rt;
		}

		__fi bool IsFeedbackLoopDepth() const
		{
			const bool afail_needs_depth = afail == PS_AFAIL::FB_ONLY || afail == PS_AFAIL::RGB_ONLY_SW_Z;
			const bool ztst_needs_depth = ztst == ZTST_GEQUAL || ztst == ZTST_GREATER;
			const bool aa1_needs_depth = aa1 == PS_AA1::TRIANGLE_SW_Z;
			return afail_needs_depth || ztst_needs_depth || aa1_needs_depth;
		}

		__fi bool HasShaderDiscard() const
		{
			return (IsAlphaTesting() && afail == PS_AFAIL::KEEP) || scanmsk || date || IsZTesting() || line_rule;
		}

		/// Disables color output from the pixel shader, this is done when all channels are masked.
		__fi void DisableColorOutput()
		{
			// remove software blending, since this will cause the color to be declared inout with fbfetch.
			blend_a = blend_b = blend_c = blend_d = 0;

			// TEX_IS_FB relies on us having a color output to begin with.
			tex_is_fb = 0;

			// no point having fbmask, since we're not writing. DATE has to stay.
			fbmask = 0;

			// nor quantizing a colour that never reaches a target, nor substituting its alpha.
			quantize_color = 0;
			substitute_alpha = 0;

			// disable both outputs.
			no_color = no_color1 = 1;
		}

		/// Disables depth output from the pixel shader.
		__fi void DisableDepthOutput()
		{
			if (afail == PS_AFAIL::RGB_ONLY_SW_Z)
			{
				afail = PS_AFAIL::RGB_ONLY;
			}

			if (aa1 == PS_AA1::TRIANGLE_SW_Z)
			{
				aa1 = PS_AA1::TRIANGLE;
			}

			if (rov_depth == PS_ROV_DEPTH::READ_WRITE)
			{
				rov_depth = PS_ROV_DEPTH::READ_ONLY;
			}
		}

		__fi bool HasColorOutput() const
		{
			return !no_color;
		}

		__fi bool HasDepthOutput() const
		{
			return zfloor || zclamp || IsFeedbackLoopDepth() || (rov_depth == PS_ROV_DEPTH::READ_WRITE);
		}

		__fi bool HasColorROV() const
		{
			return rov_color != 0;
		}

		__fi bool HasDepthROV() const
		{
			return rov_depth != PS_ROV_DEPTH::NONE;
		}

		__fi bool HasDepthROVWrite() const
		{
			return rov_depth == PS_ROV_DEPTH::READ_WRITE;
		}
	};
	static_assert(sizeof(PSSelector) == 16, "PSSelector is 12 bytes");
#pragma pack(pop)
	// TFX pipeline key layout: end.
	struct PSSelectorHash
	{
		std::size_t operator()(const PSSelector& p) const
		{
			std::size_t h = 0;
			HashCombine(h, p.key_lo, p.key_hi);
			return h;
		}
	};
#pragma pack(push, 1)
	struct SamplerSelector
	{
		union
		{
			struct
			{
				u8 tau      : 1;
				u8 tav      : 1;
				u8 biln     : 1;
				u8 triln    : 3;
				u8 lodclamp : 1;
			};
			u8 key;
		};
		SamplerSelector(): key(0) {}
		SamplerSelector(u8 k): key(k) {}
		static SamplerSelector Point() { return SamplerSelector(); }
		static SamplerSelector Linear()
		{
			SamplerSelector out;
			out.biln = 1;
			return out;
		}

		/// Returns true if the effective minification filter is linear.
		__fi bool IsMinFilterLinear() const
		{
			if (triln < static_cast<u8>(GS_MIN_FILTER::Nearest_Mipmap_Nearest))
			{
				// use the same filter as mag when mipmapping is off
				return biln;
			}
			else
			{
				// Linear_Mipmap_Nearest or Linear_Mipmap_Linear
				return (triln >= static_cast<u8>(GS_MIN_FILTER::Linear_Mipmap_Nearest));
			}
		}

		/// Returns true if the effective magnification filter is linear.
		__fi bool IsMagFilterLinear() const
		{
			// magnification uses biln regardless of mip mode (they're only used for minification)
			return biln;
		}

		/// Returns true if the effective mipmap filter is linear.
		__fi bool IsMipFilterLinear() const
		{
			return (triln == static_cast<u8>(GS_MIN_FILTER::Nearest_Mipmap_Linear) ||
					triln == static_cast<u8>(GS_MIN_FILTER::Linear_Mipmap_Linear));
		}

		/// Returns true if mipmaps should be used when filtering (i.e. LOD not clamped to zero).
		__fi bool UseMipmapFiltering() const
		{
			return (triln >= static_cast<u8>(GS_MIN_FILTER::Nearest_Mipmap_Nearest));
		}
	};
	// TFX pipeline key layout: begin. cmake/GSKeyLayoutId.cmake hashes what lies between these markers to name
	// the recorded key lists (GSDeviceVK::SetGameIdentity): a change here means old keys describe other pipelines.
	struct DepthStencilSelector
	{
		union
		{
			struct
			{
				u8 ztst : 2;
				u8 zwe  : 1;
				u8 date : 1;
				u8 date_one : 1;
				// GSAlphaBitLogicOp: a logic-op mark that also keeps the destination-alpha stencil copy
				// true: 0 leaves the stencil alone, 1 writes 0 (the test now fails), 2 writes 1.
				u8 alpha_bit_stencil : 2;

				u8 _free : 1;
			};
			u8 key;
		};
		constexpr DepthStencilSelector(): key(0) {}
		constexpr DepthStencilSelector(u8 k): key(k) {}
		static constexpr DepthStencilSelector NoDepth()
		{
			DepthStencilSelector out;
			out.ztst = ZTST_ALWAYS;
			return out;
		}
	};
	struct ColorMaskSelector
	{
		union
		{
			struct
			{
				u8 wr : 1;
				u8 wg : 1;
				u8 wb : 1;
				u8 wa : 1;

				// GSAlphaBitLogicOp: 0 none, 1 OR, 2 AND_INVERTED. Only Vulkan sets it.
				u8 logic_op : 2;
				u8 _free : 2;
			};
			struct
			{
				u8 wrgba : 4;
			};
			u8 key;
		};
		constexpr ColorMaskSelector(): key(0xF) {}
		constexpr ColorMaskSelector(u8 c): key(0) { wrgba = c; }
	};
	// TFX pipeline key layout: end.

#pragma pack(pop)
	struct alignas(16) VSConstantBuffer
	{
		GSVector2 vertex_scale;
		GSVector2 vertex_offset;
		GSVector2 texture_scale;
		GSVector2 texture_offset;
		GSVector2 point_size;
		u32 max_depth;
		float line_aa1_width;
		__fi VSConstantBuffer()
		{
			memset(static_cast<void*>(this), 0, sizeof(*this));
		}
		__fi VSConstantBuffer(const VSConstantBuffer& other)
		{
			memcpy(static_cast<void*>(this), static_cast<const void*>(&other), sizeof(*this));
		}
		__fi VSConstantBuffer& operator=(const VSConstantBuffer& other)
		{
			new (this) VSConstantBuffer(other);
			return *this;
		}
		__fi bool operator==(const VSConstantBuffer& other) const
		{
			return BitEqual(*this, other);
		}
		__fi bool operator!=(const VSConstantBuffer& other) const
		{
			return !(*this == other);
		}
		__fi bool Update(const VSConstantBuffer& other)
		{
			if (*this == other)
				return false;

			memcpy(static_cast<void*>(this), static_cast<const void*>(&other), sizeof(*this));
			return true;
		}
	};

	struct alignas(16) VSPushConstants
	{
		u32 base_vertex;
		u32 base_index;
		u32 _pad0;
		u32 _pad1;

		__fi VSPushConstants()
		{
			memset(static_cast<void*>(this), 0, sizeof(*this));
		}
		__fi VSPushConstants(const VSPushConstants& other)
		{
			memcpy(static_cast<void*>(this), static_cast<const void*>(&other), sizeof(*this));
		}
		__fi VSPushConstants& operator=(const VSPushConstants& other)
		{
			new (this) VSPushConstants(other);
			return *this;
		}
		__fi bool operator==(const VSPushConstants& other) const
		{
			return BitEqual(*this, other);
		}
		__fi bool operator!=(const VSPushConstants& other) const
		{
			return !(*this == other);
		}
		__fi bool Update(const VSPushConstants& other)
		{
			if (*this == other)
				return false;

			memcpy(static_cast<void*>(this), static_cast<const void*>(&other), sizeof(*this));
			return true;
		}
	};
	static_assert(sizeof(VSPushConstants) == 16, "VSPushConstants wrong size");

	struct alignas(16) PSConstantBuffer
	{
		GSVector4 FogColor_AREF;
		GSVector4 WH;
		GSVector4 TA_MaxDepth_Af;
		GSVector4i FbMask;

		GSVector4 HalfTexel;
		GSVector4 MinMax;
		GSVector4 LODParams;
		GSVector4 STRange;
		GSVector4i ChannelShuffle;
		GSVector2 ChannelShuffleOffset;
		GSVector2 TCOffsetHack;
		GSVector2 STScale;

		GSVector4 DitherMatrix[4];

		/// x is the texture's scale / 16 and y its reciprocal, for addressing the texture. z is the
		/// render target's scale: line width, the scaled dither's native-pixel index and the scan
		/// mask's native line all read z, because a texture from GS memory is at scale 1 whatever
		/// the target is.
		GSVector4 ScaleFactor;
		float LineCovScale;
		/// PS_SUBSTITUTE_ALPHA: the alpha byte becomes (a & SubstituteAlphaKeep) |
		/// SubstituteAlphaValue, which is the masked write's own (a & ~M) | (known & M) with the
		/// negation done here. Keep is a full 32-bit word so an alpha above 255 survives it the
		/// way the masked road's own AND leaves it alone. Not folded into FbMask: ConfigureROV
		/// overwrites that whole vector with a channel mask on any draw whose shader is not
		/// merging one, which a substituting draw's is not.
		u32 SubstituteAlphaKeep;
		u32 SubstituteAlphaValue;
		/// PS_DITHER == 1: how far to rotate the dither matrix under the native-pixel index, x in
		/// bits 0-1 and y in bits 2-3. Zero at every whole upscale, where it rotates nothing.
		/// GSRendererHW::GetDitherPhase picks it; ps_dither adds it before masking to 4x4.
		u32 DitherPhase;

		/// PS_NATIVE_TEXEL_GRID: xy is the source texel step per NATIVE pixel, per axis, already
		/// divided by the texture size so it is in the fragment's own texture-coordinate units, and
		/// zero on an axis that does not minify. z is the render target's scale. See
		/// GSNativeTexelGridPolicy.h.
		GSVector4 NativeTexelGrid;

		__fi PSConstantBuffer()
		{
			memset(static_cast<void*>(this), 0, sizeof(*this));
		}
		__fi PSConstantBuffer(const PSConstantBuffer& other)
		{
			memcpy(static_cast<void*>(this), static_cast<const void*>(&other), sizeof(*this));
		}
		__fi PSConstantBuffer& operator=(const PSConstantBuffer& other)
		{
			new (this) PSConstantBuffer(other);
			return *this;
		}
		__fi bool operator==(const PSConstantBuffer& other) const
		{
			return BitEqual(*this, other);
		}
		__fi bool operator!=(const PSConstantBuffer& other) const
		{
			return !(*this == other);
		}
		__fi bool Update(const PSConstantBuffer& other)
		{
			if (*this == other)
				return false;

			memcpy(static_cast<void*>(this), static_cast<const void*>(&other), sizeof(*this));
			return true;
		}
	};
	// For hardware rendering backends
	// TFX pipeline key layout: begin. cmake/GSKeyLayoutId.cmake hashes what lies between these markers to name
	// the recorded key lists (GSDeviceVK::SetGameIdentity): a change here means old keys describe other pipelines.
	struct BlendState
	{
		typedef u8 BlendOp; /*GSDevice::BlendOp*/
		typedef u8 BlendFactor; /*GSDevice::BlendFactor*/

		union
		{
			struct
			{
				bool enable : 1;
				bool constant_enable : 1;
				BlendOp op : 6;
				BlendFactor src_factor : 4;
				BlendFactor dst_factor : 4;
				BlendFactor src_factor_alpha : 4;
				BlendFactor dst_factor_alpha : 4;
				u8 constant;
			};
			u32 key;
		};
		constexpr BlendState(): key(0) {}
		constexpr BlendState(bool enable_, BlendFactor src_factor_, BlendFactor dst_factor_, BlendOp op_,
			BlendFactor src_alpha_factor_, BlendFactor dst_alpha_factor_, bool constant_enable_, u8 constant_)
			: key(0)
		{
			enable = enable_;
			constant_enable = constant_enable_;
			src_factor = src_factor_;
			dst_factor = dst_factor_;
			op = op_;
			src_factor_alpha = src_alpha_factor_;
			dst_factor_alpha = dst_alpha_factor_;
			constant = constant_;
		}

		// Blending has no effect if RGB is masked.
		bool IsEffective(ColorMaskSelector colormask) const;
	};
	// TFX pipeline key layout: end.

	enum class AlphaTestMode
	{
		NONE,
		KEEP,
		FEEDBACK,
		SIMPLE_FB_ONLY,
		SIMPLE_RGB_ONLY,
		SPLIT_RGB_ONLY,
		PASS_THEN_FAIL,
		NEVER,
		ABORT_DRAW
	};

	static bool HasAlphaTestSecondPass(AlphaTestMode method)
	{
		return method == AlphaTestMode::SIMPLE_FB_ONLY ||
		       method == AlphaTestMode::SIMPLE_RGB_ONLY ||
		       method == AlphaTestMode::SPLIT_RGB_ONLY ||
		       method == AlphaTestMode::PASS_THEN_FAIL ||
		       method == AlphaTestMode::NEVER;
	}

	enum class DestinationAlphaMode : u8
	{
		Off,            ///< No destination alpha test
		Stencil,        ///< Emulate using read-only stencil
		StencilOne,     ///< Emulate using read-write stencil (first write wins)
		PrimIDTracking, ///< Emulate by tracking the primitive ID of the last pixel allowed through
		Full,           ///< Full emulation (using barriers / ROV)
	};

	enum class ColClipMode : u8
	{
		NoModify = 0,
		ConvertOnly = 1,
		ResolveOnly = 2,
		ConvertAndResolve = 3,
		EarlyResolve = 4
	};

	GSTexture* rt;         ///< Render target
	GSTexture* ds;         ///< Depth stencil
	GSTexture* tex;        ///< Source texture
	GSTexture* pal;        ///< Palette texture
	const GSVertex* verts; ///< Vertices to draw
	const u16* indices;    ///< Indices to draw
	u32 nverts;            ///< Number of vertices
	u32 nindices;          ///< Number of indices
	u32 indices_per_prim;  ///< Number of indices that make up one primitive
	u32 logic_op_split;    ///< With colormask.logic_op set: the indices before this one take that op, the rest the opposite (GSAlphaBitLogicOp.h). 0 = one op for the whole draw.
	u8 date_copy;          ///< GSAlphaBitLogicOp::DateCopy: 1 = a Stencil DATE draw that may reuse the stencil copy left by the previous one in the same render pass, and leaves it true.
	const std::vector<size_t>* drawlist;          ///< For reducing barriers on sprites
	const std::vector<GSVector4i>* drawlist_bbox; ///< For RT copy when barriers not available.
	GSVector4i scissor; ///< Scissor rect
	GSVector4i drawarea; ///< Area in the framebuffer which will be modified.
	GSVector4i samplearea; ///< Area in the texture which will be sampled.
	Topology topology;  ///< Draw topology

	alignas(8) PSSelector ps;
	VSSelector vs;

	BlendState blend;
	SamplerSelector sampler;
	ColorMaskSelector colormask;
	DepthStencilSelector depth;

	bool require_one_barrier;  ///< Require texture barrier before draw (also used to requst an rt copy if texture barrier isn't supported)
	bool require_full_barrier; ///< Require texture barrier between all prims
	bool offset_read_hits_write; ///< An offset read of the RT whose filter reaches pixels this draw writes; see GSDrawRoadDraw
	bool raster_order;         ///< The draw's barriers were dropped on a road that orders overlapping primitives only on request (FeatureSupport::declared_loop_overlap_needs_raster_order), and its primitives may overlap: the backend must request rasterization-order access.
	GSDrawRoad road;           ///< How the draw's self-read is served; decided by the renderer, see GSDrawRoad.h

	enum : u32
	{
		TEX_HAZARD_NONE,
		TEX_HAZARD_RT,
		TEX_HAZARD_DEPTH,
	} tex_hazard;

	AlphaTestMode alpha_test;

	DestinationAlphaMode destination_alpha;
	SetDATM datm;
	bool line_expand;
	bool ds_scratch; ///< ds is a temporary only this draw uses: nothing before or after it needs its contents.

	struct AlphaPass
	{
		alignas(8) PSSelector ps;
		bool enable : 1;
		bool require_one_barrier : 1;
		bool require_full_barrier : 1;
		ColorMaskSelector colormask;
		DepthStencilSelector depth;
		float ps_aref;
	};
	static_assert(sizeof(AlphaPass) == 24, "alpha pass is 24 bytes");

	AlphaPass alpha_second_pass;

	struct BlendMultiPass
	{
		BlendState blend;
		bool enable : 1;
		u8 no_color1 : 1;
		u8 blend_hw : 3; // HWBlendType
		u8 dither : 2;
		/// The second pass runs the first pass's shader with its software-blend bits (blend_a, blend_b,
		/// blend_d, blend_mix) cleared. blend_hw types 1-3 are only a pure function of the colour and
		/// alpha when those are clear: with them set the shader takes its software-blend branch, where
		/// the same codes mean something else.
		u8 clear_sw_blend : 1;

		/// Turns the first pass's pixel shader selector into the second pass's. Every backend that runs
		/// the second pass takes the selector from here, so they cannot differ on what it changes.
		void ApplyTo(PSSelector& ps) const
		{
			ps.no_color1 = no_color1;
			ps.blend_hw = blend_hw;
			ps.dither = dither;
			if (clear_sw_blend)
			{
				ps.blend_a = 0;
				ps.blend_b = 0;
				ps.blend_d = 0;
				ps.blend_mix = 0;
			}
		}
	};
	static_assert(sizeof(BlendMultiPass) == 8, "blend multi pass is 8 bytes");

	BlendMultiPass blend_multi_pass;

	/// Non-zero: draw this colclip draw at native resolution, dividing the target's size by this
	/// scale, then resolve back with point sampling. Set only for +-1 counter draws, and only when
	/// the device reports native_counter_draws. See GSRendererHW::IsColClipCounterDraw().
	float colclip_native_scale;

	/// A colour-wrap counter draw counted in the stencil buffer instead of the colour-clip copy (see
	/// GSRendererHW::SetupStencilCounterDraw). The indices are sorted by the sign of the step: the
	/// primitives before `minus_start` add +step to the written colour channels, the rest -step, and
	/// primitives that add nothing are left out when nothing else of theirs is written. The backend
	/// draws the two runs with stencil INCR_WRAP and DECR_WRAP (colour writes limited to alpha, which
	/// the draw writes as usual), then adds step * count mod 256 into the RGB channels the colour mask
	/// enables. Only set when the device reports stencil_counter.
	struct StencilCounter
	{
		u32 minus_start; ///< First index of the -step primitives.
		u8 step[3];      ///< The +step per RGB channel, in the target's 8-bit units (0x08 on a 16-bit target); 0 where unwritten.
		bool enable;
	} stencil_counter;

	VSConstantBuffer cb_vs;
	PSConstantBuffer cb_ps;
	
	// These are here as they need to be preserved between draws, and the state clear only does up to the constant buffers.
	ColClipMode colclip_mode;
	GIFRegFRAME colclip_frame;
	GSVector4i colclip_update_area; ///< Area in the framebuffer which colclip will modify;

	__fi bool IsFeedbackLoopRT(const PSSelector& ps) const
	{
		return ps.IsFeedbackLoopRT() || (tex_hazard == TEX_HAZARD_RT);
	}

	__fi bool IsFeedbackLoopDepth(const PSSelector& ps) const
	{
		return ps.IsFeedbackLoopDepth() || (tex_hazard == TEX_HAZARD_DEPTH);
	}
	
	bool IsBlending()
	{
		return blend.enable || blend_multi_pass.enable || ps.IsSWBlending();
	}

	/// Maps a PS2 alpha test onto the four comparisons the shader implements.
	///
	/// The GS compares eight-bit integers, so the four missing comparisons come from
	/// nudging AREF by half a step: LESS is LEQUAL against a reference a hair below,
	/// GREATER is GEQUAL against one a hair below the next integer. The nudge is two
	/// ULP at the top of the range, so it can never land between two representable
	/// alphas. invert_test asks for the complement instead, which is what a second
	/// pass over the failing fragments needs.
	///
	/// It lives here, beside the PS_ATST enum it produces, rather than as a private of
	/// GSRendererHW, so a second hardware draw path reaches one definition instead of
	/// copying it -- a drift between two copies would be a silent one-level difference
	/// exactly at the test boundary, the hardest kind of divergence to notice.
	static void GetAlphaTestPS(u32 atst, u8 aref, bool invert_test, PS_ATST& ps_atst_out, float& aref_out)
	{
		static constexpr u32 inverted_atst[] = {
			ATST_ALWAYS, ATST_NEVER, ATST_GEQUAL, ATST_GREATER, ATST_NOTEQUAL, ATST_LESS, ATST_LEQUAL, ATST_EQUAL};

		constexpr float small_val = 0x100p-23f;

		switch (invert_test ? inverted_atst[atst & 7] : atst)
		{
			case ATST_LESS:
				aref_out = static_cast<float>(aref) - small_val;
				ps_atst_out = PS_ATST::LEQUAL;
				break;
			case ATST_LEQUAL:
				aref_out = static_cast<float>(aref) - small_val + 1.0f;
				ps_atst_out = PS_ATST::LEQUAL;
				break;
			case ATST_GEQUAL:
				aref_out = static_cast<float>(aref) - small_val;
				ps_atst_out = PS_ATST::GEQUAL;
				break;
			case ATST_GREATER:
				aref_out = static_cast<float>(aref) - small_val + 1.0f;
				ps_atst_out = PS_ATST::GEQUAL;
				break;
			case ATST_EQUAL:
				aref_out = static_cast<float>(aref);
				ps_atst_out = PS_ATST::EQUAL;
				break;
			case ATST_NOTEQUAL:
				aref_out = static_cast<float>(aref);
				ps_atst_out = PS_ATST::NOTEQUAL;
				break;
			case ATST_NEVER:
			case ATST_ALWAYS:
			default:
				// The shader never reads AREF under NONE, but every caller copies aref_out
				// into the PS constant buffer regardless, and an unset local there is an
				// uninitialised read that also defeats the constant-buffer dedupe.
				aref_out = 0.0f;
				ps_atst_out = PS_ATST::NONE;
				break;
		}
	}

	// Dumping
	static void DumpConfig(const std::string& path, const GSHWDrawConfig& conf,
		bool ps = true, bool vs = true, bool bs = true, bool dss = true, bool ss = true, bool asp = true, bool bmp = true,
		bool cbvs = true, bool cbps = true);
};

static inline u32 GetExpansionFactor(GSHWDrawConfig::VSExpand expand)
{
	switch (expand)
	{
		case GSHWDrawConfig::VSExpand::Point:
		case GSHWDrawConfig::VSExpand::Line:
		case GSHWDrawConfig::VSExpand::LineAA1:
		case GSHWDrawConfig::VSExpand::LineRule:
			return 4;
		case GSHWDrawConfig::VSExpand::Sprite:
			return 2;
		case GSHWDrawConfig::VSExpand::TriangleAA1:
			return 13;
		default:
			return 1;
	}
}

static inline u32 GetVertexAlignment(GSHWDrawConfig::VSExpand expand)
{
	switch (expand)
	{
		case GSHWDrawConfig::VSExpand::Sprite:
			// Sprite expand does a 2-4 expansion, and relies on the low bit of the vertex ID to figure out if it's the first or second coordinate.
			return 2;
		default:
			return 1;
	}
}

class GSPassScheduler;
class GSRowEmitter;

class GSDevice : public GSAlignedClass<32>
{
	/// Emits queued draws through DoRenderHW, which is protected.
	friend class GSPassScheduler;

public:
	enum class PresentResult
	{
		OK,
		FrameSkipped,
		DeviceLost
	};

	enum class DebugMessageCategory
	{
		Cache,
		Reg,
		Debug,
		Message,
		Performance
	};

	// clang-format off
	struct FeatureSupport
	{
		bool broken_point_sampler : 1; ///< Issue with AMD cards, see tfx shader for details
		bool vs_expand            : 1; ///< Supports expanding points/lines/sprites in the vertex shader
		bool sprite_edge_clamp    : 1; ///< The shaders implement PSSelector::sprite_edge_clamp.
		bool sprite_ramp          : 1; ///< The shaders implement PSSelector::sprite_ramp.
		bool line_rule            : 1; ///< The shaders implement VSExpand::LineRule and PSSelector::line_rule: lines at native resolution draw as one quad each.
		bool primitive_id         : 1; ///< Supports primitive ID for use with prim tracking destination alpha algorithm
		bool texture_barrier      : 1; ///< Supports sampling rt and hopefully texture barrier
		bool multidraw_fb_copy    : 1; ///< Replacement for texture barrier.
		bool cheap_rt_feedback_read : 1; ///< A feedback read costs nothing structural — no render-pass break, no tile flush — so the renderer may take one on a draw that did not need it. ⚠️ `!texture_barrier` is NOT a substitute: it is equally true of every driver on the RT-copy feedback workaround, where the read is the most expensive one we have.
		bool alpha_bit_logic_op   : 1; ///< A draw that writes only alpha bit 7 (32-bit frame, FBMSK 0x7FFFFFFF) sets or clears it with a Vulkan logic op instead of reading the target for the shader-emulated mask. Vulkan only, with the logicOp feature, on the road where an ordered read costs a wait per draw (ordered_read_costs_per_draw). See GSAlphaBitLogicOp.h.
		bool fast_stencil_shadow  : 1; ///< The alpha stencil counter (flat triangles storing their own pixel's alpha times 127/128 or 130/128) is drawn by one dual-source blend instead of a render-target read, and the hardware renderer stops auto-flush from splitting it. Set by Vulkan only, with dual-source blending, on the copy road (each read is a pass break plus a copy) or on a declared feedback loop (each read is in-pass but auto-flush still splits the volume). See GSFastStencilShadow.h. ⚠️ Never infer it from `!texture_barrier`: that bit says whether an in-pass read is legal, not what a read costs, and D3D11 runs without barriers too, with cheap copies and no shader for it.
		bool provoking_vertex_last: 1; ///< Supports using the last vertex in a primitive as the value for flat shading.
		bool point_expand         : 1; ///< Supports point expansion in hardware.
		bool line_expand          : 1; ///< Supports line expansion in hardware.
		bool dxt_textures         : 1; ///< Supports DXTn texture compression, i.e. S3TC and BC1-3.
		bool bptc_textures        : 1; ///< Supports BC6/7 texture compression.
		bool astc_textures        : 1; ///< Can create and sample every standard 2D ASTC LDR UNORM format used by the replacement loader.
		bool framebuffer_fetch    : 1; ///< Can sample from the framebuffer without texture barriers.
		bool feedback_loop_layout : 1; ///< The backend reaches an attachment it also writes through the attachment-feedback-loop image layout and an ordinary sampler, rather than through an in-tile read. Vulkan-only, and mutually exclusive with `framebuffer_fetch` there.
		bool framebuffer_fetch_orders_overlap : 1; ///< Framebuffer fetch also orders overlapping primitives *within* a single draw, so a full barrier is redundant. Vulkan's rasterization-order attachment access, Metal's programmable blending and GL's ARM_shader_framebuffer_fetch all guarantee this by spec; GL's EXT_shader_framebuffer_fetch does not deliver it in practice.
		bool declared_feedback_loop_orders_overlap : 1; ///< The backend declares an attachment feedback loop on the pipeline and the attachment layout, and the driver answers by ordering overlapping primitives within one draw -- the same licence `framebuffer_fetch_orders_overlap` carries, earned a different way (Adreno/Turnip runs a declared-loop pass untiled with a coherent destination read). Set only by the Vulkan backend on the declared-loop road; see GSSelfReadRoadPolicy.h. ⚠️ The ordering is per PIXEL, so an offset read of the target keeps its one barrier on this road instead of taking the copy the in-tile read needs -- see GSDrawRoad.h.
		bool declared_loop_overlap_needs_raster_order : 1; ///< On the driver-ordered declared-loop road, the driver orders overlapping primitives within one draw only for a pipeline that requests rasterization-order attachment access. The renderer marks the draws that need it (GSHWDrawConfig::raster_order) and the backend requests it for those pipelines only. Set by the Vulkan backend for our generation-2 Turnip on Adreno 7xx, where the per-overlap wait is expensive.
		bool ordered_read_costs_per_draw : 1; ///< The driver-ordered road still waits for the GPU to drain before each draw that reads the destination (our generation-2 Turnip on Adreno 7xx). GSCopyRoadBlendingPolicy.h treats that road like the barrier road on such a device.
		bool barrier_read_costs_per_draw : 1; ///< A per-draw texture barrier on this device was measured to cost about what a per-draw copy of the target does, as it does on a tiler: Adreno under Turnip and Apple silicon under Honeykrisp. Set by the Vulkan backend only. GSCopyRoadBlendingPolicy.h reads it to decide whether a destination read on the barrier road is expensive; everywhere it is false -- desktop Vulkan, GL, D3D, Metal -- the barrier road is treated as cheap, as it was before the policy existed.
		bool stencil_buffer       : 1; ///< Supports stencil buffer, and can use for DATE.
		bool stencil_on_request   : 1; ///< Depth buffers carry a stencil aspect only when created for stencil use (GSTexture::Usage::Stencil), because the device compresses depth alone but not depth with stencil. Vulkan only (PanVK on Bifrost).
		bool date_reads_without_depth : 1; ///< DATE on a draw without a depth buffer avoids what a temporary depth buffer costs a tiler: read-only and non-overlapping draws read the target, and the rest neither load nor store theirs. Vulkan only (PanVK on Bifrost).
		bool cas_sharpening       : 1; ///< Supports sufficient functionality for contrast adaptive sharpening.
		bool depth_base           : 1; ///< Can copy a depth buffer without its base (GSTexture::GetDepthBase, DoCopyDepthWithoutBase), so one may be given. Vulkan only.
		bool test_and_sample_depth: 1; ///< Supports concurrently binding the depth-stencil buffer for sampling and depth testing.
		bool no_ps2_z_quantization: 1; ///< Skip PS2 32-bit-fixed Z floor (saves SPIR-V DepthReplacing → re-enables early-ZS on tilers).
		bool depth_feedback       : 1; ///< Depth feedback loops can be done with DS directly (otherwise need to copy to separate RT).  Implies `feedback_loops`.
		bool aa1                  : 1; ///< Supports the GS AA1 feature.
		bool rov                  : 1; ///< Supports rasterizer ordered views for both depth and color.
		bool metalfx_spatial      : 1; ///< Supports Apple MetalFX spatial upscaling (Metal backend, macOS 13+).
		bool fsr1                 : 1; ///< Supports AMD FidelityFX Super Resolution 1 (two compute passes).
		bool sgsr                 : 1; ///< Supports Qualcomm Snapdragon Game Super Resolution 1 (one compute pass).
		bool dual_source_blend    : 1; ///< Supports a second fragment output (SRC1) as a hardware blend factor.
		bool broken_mad_deinterlace : 1; ///< Driver can't reliably preserve/read the two-bank FastMAD history target.
		bool broken_blend_constant : 1; ///< Driver applies a CONST_COLOR / INV_CONST_COLOR blend factor as if the constant were zero. A fixed (AFIX) factor rides the second fragment output instead -- see GSBlendConstantPolicy.h.
		bool native_counter_draws : 1; ///< Can draw a fresh convert-and-resolve colclip draw at native resolution (GSHWDrawConfig::colclip_native_scale).
		bool stencil_counter : 1; ///< Can count a colour-wrap counter draw in the stencil buffer and add the count into the target (GSHWDrawConfig::stencil_counter). Vulkan only: needs the stencil buffer and a sampled stencil aspect.
		bool destination_alpha_loop : 1; ///< Copy road for self-reads, except a destination-alpha draw in the stencil-one mode, which reads the target in the pass under a declared feedback loop with one barrier instead of building its stencil in a setup pass. Vulkan only (Turnip on the Adreno 613); see GSSelfReadRoadPolicy.h.
		GSFeedbackCarry feedback_carry; ///< Which draws may keep the open pass's feedback-loop bits. Vulkan only; see GSDrawRoad.h.
		u8 sub_texel_precision_bits; ///< Fractional bits the sampler keeps of a texel coordinate (Vulkan's subTexelPrecisionBits), so how far it may round one. 0 = not known; read as Vulkan's minimum, 4.
		FeatureSupport()
		{
			memset(this, 0, sizeof(*this));
			// Desktop backends (GL 3.3+, Metal, DX) always support this. GLES and Vulkan override it
			// after querying the device, because mobile GPUs (notably Mali) may omit dual-source
			// blending. When absent, GSRendererHW emulates SRC1 blend equations in-shader per-draw
			// instead of forcing a global high blending-accuracy level. Ported from sashkinbro/EmuCoreX.
			dual_source_blend = true;
		}
		/// Supports feedback loops through either texture barriers or rt copies.
		bool feedback_loops() const { return texture_barrier || multidraw_fb_copy; }
		/// Supports reading the depth a draw also writes. Metal on iOS has framebuffer fetch without texture barriers.
		bool depth_feedback_loops() const { return feedback_loops() || framebuffer_fetch; }
	};

	struct MultiStretchRect
	{
		GSVector4 src_rect;
		GSVector4 dst_rect;
		GSTexture* src;
		Filter filter;
		GSHWDrawConfig::ColorMaskSelector wmask; // 0xf for all channels by default
	};

	/// One display circuit's top band in the merge. The field-direct presentation shifts what the
	/// merge READS rather than where it draws, and leans on the sampler's clamp to fill the rows
	/// that shift exposes at the top of the circuit's rect. The clamp is at the texture's edge, so
	/// it supplies the rect's own first row only when the rect starts at the texture top; when it
	/// does not, the merge draws this band with the circuit's own pipeline and blend state instead.
	/// src is a zero-height rect on the centre of the rect's first texel row, so every destination
	/// row in dst repeats that row. See GSFieldShiftPolicy.h.
	struct MergeTopBand
	{
		GSVector4 src;
		GSVector4 dst;
		bool enabled = false;
	};

	struct TextureRecycleDeleter
	{
		void operator()(GSTexture* const tex);
	};
	using RecycledTexture = std::unique_ptr<GSTexture, TextureRecycleDeleter>;

	// TFX pipeline key layout: begin. cmake/GSKeyLayoutId.cmake hashes what lies between these markers to name
	// the recorded key lists (GSDeviceVK::SetGameIdentity): a change here means old keys describe other pipelines.
	enum BlendFactor : u8
	{
		// HW blend factors
		SRC_COLOR,   INV_SRC_COLOR,   DST_COLOR,  INV_DST_COLOR,
		SRC1_COLOR,  INV_SRC1_COLOR,  SRC_ALPHA,  INV_SRC_ALPHA,
		DST_ALPHA,   INV_DST_ALPHA,   SRC1_ALPHA, INV_SRC1_ALPHA,
		CONST_COLOR, INV_CONST_COLOR, CONST_ONE,  CONST_ZERO,
	};
	enum BlendOp : u8
	{
		// HW blend operations
		OP_ADD, OP_SUBTRACT, OP_REV_SUBTRACT
	};
	// TFX pipeline key layout: end.
	// clang-format on

protected:
	std::string m_name = "Unknown";
	/// Why Create() failed, when the backend knows and has not reported it itself. GSopen adds it
	/// to its "Failed to create render device" report.
	std::string m_create_error;
	FeatureSupport m_features;
	u32 m_max_texture_size = 0;
	// ★ Unknown, NOT Adreno. Defaulting to a real vendor meant every backend that never calls
	// SetRuntimeGPUProfile (Vulkan, Metal, DX12 — none of them did) silently identified as Adreno,
	// and so did desktop OpenGL on anything not-Mali. That made IsAdrenoGPUProfile() fire
	// Adreno-only workarounds on Apple Silicon, and made IsMaliGPUProfile() permanently false under
	// Vulkan. Unknown means "no vendor quirks", which is the only safe thing to assume before detection.
	RuntimeGpuProfile m_runtime_gpu_profile = RuntimeGpuProfile::Unknown;
	// Per-vendor mobile GPU identity + GS tuning (pool sizes / ages / constrained), resolved from the
	// GPU-profile system (sashkinbro/EmuCoreX). Drives texture/target pool sizing on Android below.
	MobileGpuIdentity m_mobile_gpu_identity;
	MobileGsTuning m_mobile_gs_tuning;
	// Resolved driver identity + the workarounds the driver-bug database says this exact
	// driver needs. Kept beside the GPU identity because the two answer different questions:
	// the identity is "which silicon", this is "which blob", and the blob is what actually
	// miscompiles shaders (see GSGPUDriverProfile.cpp). Empty/conservative until a backend
	// resolves it, so a device with no matching rule behaves exactly as it did before.
	MobileDriverProfile m_mobile_driver_profile;

	struct
	{
		u32 start, count;
	} m_vertex = {};
	struct
	{
		u32 start, count;
	} m_index = {};

	u32 m_frame = 0; // for ageing the pool
	u32 m_frames_since_pool_cleanup = 0;
	u32 m_depth_stencil_until = 0; // stencil_on_request: new depth gets stencil while m_frame is below this

private:
	std::array<FastList<GSTexture*>, 2> m_pool; // [texture, target]
	u64 m_pool_memory_usage = 0;

	static const std::array<HWBlend, 3*3*3*3> m_blendMap;

protected:
	static constexpr int NUM_INTERLACE_SHADERS = 6;
	static constexpr float MAD_SENSITIVITY = 0.08f;
	static constexpr u32 MAX_POOLED_TARGETS = 300;
	static constexpr u32 MAX_TARGET_AGE = 20;
	static constexpr u32 MAX_POOLED_TEXTURES = 300;
	static constexpr u32 MAX_TEXTURE_AGE = 10;
	static constexpr u32 NUM_CAS_CONSTANTS = 12; // 8 plus src offset x/y, 16 byte alignment
	// Five uvec4s: EASU's con0..con3 plus FSR's "Sample" vector. RCAS only reads con0 and
	// Sample, but Sample still decorates to byte offset 64, so both passes push all 80 bytes
	// - a short push leaves Sample undefined and the shader squares the whole image.
	static constexpr u32 NUM_FSR1_CONSTANTS = 20;
	/// dstSize(2) + uvOffset(2) + uvScale(2) + srcSize(2) + invSrcSize(2) + edgeSharpness(1),
	/// as u32 words. Mixed uint/float, so the host packs it rather than the type saying so.
	static constexpr u32 NUM_SGSR_CONSTANTS = 11;
	/// Plain and edge-direction. Two modules from one file, like FSR1's two passes: the variant
	/// is a preprocessor gate, so it cannot be a specialization constant.
	static constexpr u32 NUM_SGSR_PIPELINES = 2;
	static constexpr u32 EXPAND_BUFFER_SIZE = sizeof(u16) * 16383 * 6;

	WindowInfo m_window_info;
	GSVSyncMode m_vsync_mode = GSVSyncMode::Disabled;
	bool m_allow_present_throttle = false;
	/// Between RecordPresentAhead and the end of that present: the commands recorded now run before the ones pending, so
	/// they must not take a texture from the pool that the pending ones use.
	bool m_recording_ahead = false;
	/// See PresentHeld. Written by the thread that has the device; the GS thread also reads it while it has no work.
	std::atomic<bool> m_present_held{false};

	bool m_present_has_new_frame = false;
	bool m_present_has_new_picture = false;
	struct PresentGeometry
	{
		GSVector4i src_rect = GSVector4i::zero(); ///< the game's visible area in GetCurrent(), texture pixels
		GSVector4 draw_rect = GSVector4::zero();  ///< where it lands in the presentation, pixels
		bool linear = false;                      ///< bilinear, else nearest
		bool plain = false;                       ///< the present is nothing but that scaled blit
	};
	PresentGeometry m_present_geometry;
	u64 m_last_frame_displayed_time = 0;

	GSTexture* m_merge = nullptr;
	GSTexture* m_weavebob = nullptr;
	GSTexture* m_blend = nullptr;
	GSTexture* m_mad = nullptr;
	GSTexture* m_target_tmp = nullptr;
	// The chain's input and output below 100% Shader Resolution (see ApplyShaderChain).
	GSTexture* m_shader_chain_in = nullptr;
	GSTexture* m_shader_chain_out = nullptr;
	GSTexture* m_current = nullptr;
	/// Whether the backend holds a chain, so ApplyShaderChain knows there is one to free.
	bool m_shader_chain_loaded = false;
	/// The frame the shader chain ran on this vsync, before it was shaded, for frame generation:
	/// it generates from this and shades each generated frame itself, so the chain's scanlines and
	/// masks are drawn onto every frame instead of being interpolated. [out_size] is the size the
	/// chain drew at (below 100% Shader Resolution, smaller than the shaded GetCurrent()). Set by
	/// ApplyShaderChain, cleared by every Merge that doesn't run the chain.
	struct ShaderChainSource
	{
		GSTexture* tex = nullptr;
		GSVector2i out_size = GSVector2i(0, 0);
		/// What the chain read: [tex]'s size, or smaller below 100% Shader Resolution. A generated
		/// frame has to go in at this size too; see GSDeviceVK::EndPresent.
		GSVector2i in_size = GSVector2i(0, 0);
	};
	ShaderChainSource m_chain_source;
	GSTexture* m_cas = nullptr;
	GSTexture* m_mfx_output = nullptr; ///< MetalFX spatial upscale destination (Metal backend).
	GSTexture* m_fsr1_easu = nullptr; ///< FSR1 EASU output, at display size; RCAS reads it back.
	GSTexture* m_fsr1_output = nullptr; ///< FSR1 RCAS output, the texture actually presented.
	GSTexture* m_sgsr_output = nullptr; ///< SGSR output. One pass, so one target, unlike FSR1.
	GSTexture* m_colclip_rt = nullptr; ///< Temp hw colclip texture
	GSTexture* m_ds_as_rt = nullptr; ///< Depth as color

	/// Render passes are coalesced by holding draws here until something needs to observe
	/// the target. See GSPassScheduler and FlushDeferredDraws().
	std::unique_ptr<GSPassScheduler> m_pass_scheduler;
	/// The order rows are recorded in, and the last base's twin key (GSRowEmitter.h). Only where the backend says rows
	/// may wait (m_rows_defer) and the render-pass scheduler is off.
	std::unique_ptr<GSRowEmitter> m_rows;
	u64 m_rows_serial = 0; ///< raised by every DrawRow: what a backend asks about one row it may keep for that row
	bool m_rows_defer = false;
	u32 m_deferred_draw_count = 0;
	bool m_flushing = false;

	/// Textures the texture cache has finished with, but which queued draws still read or
	/// write. They go back into the pool once those draws have run - returning them any
	/// earlier would let FetchSurface hand out a texture that is about to be sampled.
	std::vector<GSTexture*> m_deferred_recycle;

	void FlushDeferredDrawsImpl();
	GSTexture* CopyPlainDepth(GSTexture* t);
	void RemoveDepthBaseImpl(GSTexture* t);
	void DrawMultiStretchRectsPlainDepth(const MultiStretchRect* rects, u32 num_rects, GSTexture* dTex, ShaderConvertSelector shader);

	/// Before texels go from sTex to dTex. `raw`: stored depths are copied as they are, so dTex may take over sTex's base.
	/// Returns the texture to read in place of sTex, for RecyclePlainDepth().
	__fi GSTexture* MatchDepthBases(GSTexture* sTex, GSTexture* dTex, bool raw)
	{
		if ((sTex->GetDepthBase() | (dTex ? dTex->GetDepthBase() : 0)) != 0) [[unlikely]]
			return MatchDepthBasesImpl(sTex, dTex, raw);
		return sTex;
	}
	GSTexture* MatchDepthBasesImpl(GSTexture* sTex, GSTexture* dTex, bool raw);
	bool DeferredDrawsReference(const GSTexture* tex) const;

	bool AcquireWindow(bool recreate_window);

	virtual GSTexture* CreateSurface(GSTexture::Usage usage, int width, int height, int levels, GSTexture::Format format) = 0;

	/// Makes tex a colour texture of this size that a compute shader can write, unless it is one already. On failure
	/// logs name, leaves tex null and returns false.
	bool ResizeShaderWriteTexture(GSTexture*& tex, int width, int height, const char* name);

	/// Deletes the pooled textures that have not been used for GetPoolMaxAge() frames.
	void EvictOldPoolTextures();

	virtual void DoMerge(GSTexture* sTex[3], GSVector4* sRect, GSTexture* dTex, GSVector4* dRect, const MergeTopBand* top_band, const GSRegPMODE& PMODE, const GSRegEXTBUF& EXTBUF, u32 c, const Filter filter) = 0;
	virtual void DoInterlace(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect, ShaderInterlace shader, Filter filter, const InterlaceConstantBuffer& cb) = 0;
	virtual void DoFXAA(GSTexture* sTex, GSTexture* dTex) = 0;
	virtual void DoShadeBoost(GSTexture* sTex, GSTexture* dTex, const float params[4]) = 0;
	/// Run the librashader filter chain from sTex into dTex. Returns false when the
	/// backend has no chain support, the preset failed to load, or the frame was
	/// skipped — the caller then leaves m_current alone, so an unsupported backend or
	/// a bad preset degrades to "no shader" instead of a black screen. NOT pure: only
	/// the Vulkan/OpenGL devices override it, everything else keeps the no-op.
	virtual bool DoApplyShaderChain(GSTexture* sTex, GSTexture* dTex) { return false; }

	/// Frees what the chain holds, a render target and a pipeline per pass. Only the
	/// librashader backends implement it.
	virtual void ReleaseShaderChain() {}

	/// Generation of the parameter-override store, bumped on every SetShaderChainParams.
	/// A backend compares this against its own last-applied generation to decide whether
	/// there is anything to do — it is an atomic load, so the per-frame check costs no
	/// lock. Zero means nothing has ever been pushed.
	static u64 GetShaderChainParamGeneration();

	/// Copies the queued overrides into [out] when they belong to [preset], returning false
	/// (and leaving [out] alone) when the store holds another preset's values or none at
	/// all. Takes the lock, so call it only once the generation says something changed.
	static bool GetShaderChainParams(const std::string& preset, std::vector<std::pair<std::string, float>>* out);

	/// Bumped by RetryShaderChain; a backend that latched a failed preset tries it again once it moves.
	static u64 GetShaderChainRetry();

	/// Records why the chain built for [preset] failed; an empty preset clears it.
	static void SetShaderChainError(std::string preset, std::string message);

	/// Resolves CAS shader includes for the specified source.
	static bool GetCASShaderSource(std::string* source);

	/// Applies CAS and writes to the destination texture, which should be a shader writeable texture.
	virtual bool DoCAS(GSTexture* sTex, GSTexture* dTex, bool sharpen_only, const std::array<u32, NUM_CAS_CONSTANTS>& constants) = 0;

	/// Upscales sTex to width x height with MetalFX, into m_mfx_output, which it makes itself because
	/// the scaler says what usage that texture needs. Only the Metal backend overrides it.
	virtual bool DoMetalFXSpatial(GSTexture* sTex, int width, int height) { return false; }

	/// Resolves FSR1 shader includes for the specified source, and prepends the #version line
	/// plus the FSR_PASS_EASU gate. The pass cannot be a specialization constant: it decides
	/// which function bodies ffx_fsr1.h emits at all, which is a preprocessor-time question.
	static bool GetFSR1ShaderSource(std::string* source, bool easu_pass);

	/// FSR1 pass 1 (EASU): edge-adaptive spatial upsample from sTex to dTex's size.
	/// FSR1 pass 2 (RCAS): robust contrast-adaptive sharpen, same size in and out.
	/// Both no-op in the base class so only the backends that gate Features().fsr1 on need them.
	virtual bool DoFSR1EASU(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_FSR1_CONSTANTS>& constants) { return false; }
	virtual bool DoFSR1RCAS(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_FSR1_CONSTANTS>& constants) { return false; }

	/// SGSR: edge-directed spatial upsample from sTex to dTex's size, in a single dispatch.
	/// No-op in the base class, like the FSR1 pair above.
	virtual bool DoSGSR(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_SGSR_CONSTANTS>& constants,
		bool edge_direction) { return false; }

	/// Perform texture operations for ImGui
	void UpdateImGuiTextures();

protected:
	// Entry point to the renderer-specific StretchRect code.
	virtual void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
		ShaderConvertSelector shader, Filter filter) = 0;
	void DoStretchRectWithAssertions(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
		ShaderConvertSelector shader, Filter filter);

	/// Serves a StretchRect through CopyRect when the two are equivalent, returning whether it did.
	/// A stretch is a draw, so it needs a render pass of its own and the pass it interrupted has to
	/// be restarted afterwards -- two pass boundaries where an image copy costs one.
	bool TryStretchRectAsCopy(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
		ShaderConvertSelector shader);

	/// Backend entry points for work that reads or writes texture contents. These are
	/// reached only through the public non-virtual wrappers of the same name, which run
	/// FlushDeferredDraws() first — see that function for why the indirection exists.
	/// Backends may call them directly on themselves to skip the (re-entrant) flush.
	virtual void DoCopyRect(GSTexture* sTex, GSTexture* dTex, const GSVector4i& r, u32 destX, u32 destY) = 0;
	/// Copies all of sTex to dTex, of the same size and format, adding `base` to every stored depth but 0.
	/// See FeatureSupport::depth_base.
	virtual void DoCopyDepthWithoutBase(GSTexture* sTex, GSTexture* dTex, u32 base) {}
	virtual void DoDrawMultiStretchRects(const MultiStretchRect* rects, u32 num_rects, GSTexture* dTex, ShaderConvertSelector shader);
	virtual void DoUpdateCLUTTexture(GSTexture* sTex, float sScale, u32 offsetX, u32 offsetY, GSTexture* dTex, u32 dOffset, u32 dSize) = 0;
	virtual void DoConvertToIndexedTexture(GSTexture* sTex, float sScale, u32 offsetX, u32 offsetY, u32 SBW, u32 SPSM, GSTexture* dTex, u32 DBW, u32 DPSM) = 0;
	virtual void DoFilteredDownsampleTexture(GSTexture* sTex, GSTexture* dTex, u32 downsample_factor, const GSVector2i& clamp_min, const GSVector4& dRect) = 0;
	virtual void DoRenderHW(GSHWDrawConfig& config) = 0;
	/// Draws one state-table row on the bases' side: now, or into the backend's open group, which is recorded before
	/// anything else is (GSRowEmitter.h). The default is the ordinary draw.
	virtual void DoDrawRow(GSHWDrawConfig& config, GSRowDeviceCache& cache) { DoRenderHW(config); }

	// The row emitter's backend (GSRowEmitter.h). Only where m_rows_defer.
	/// Takes a row into the backend's open group of the bases' side, or opens one with it (recording an open group it
	/// cannot join first). False: the row is drawn now, after the open group (RowsRecordOpen, then DoDrawRow).
	virtual bool RowsJoin(GSHWDrawConfig& config, GSRowDeviceCache& cache) { return false; }
	/// Records the backend's open group of the bases' side, if there is one.
	virtual void RowsRecordOpen() {}
	/// Holds the twin of the remembered base: writes what it needs to record it later, after later bases. False: not
	/// held, and the twin is drawn now.
	virtual bool RowsHoldTwin(GSHWDrawConfig& config, GSRowDeviceCache& cache) { return false; }
	/// Whether a base may be recorded ahead of the held twins without changing the pass it is drawn in.
	virtual bool RowsMayGoAhead(const GSHWDrawConfig& config) { return true; }
	/// Records what the backend holds: its open group of the bases' side, then the held twins in arrival order.
	virtual void RowsEmit() {}
	/// Forgets what the backend holds without recording it (the device is going away).
	virtual void RowsDrop() {}
	/// Whether the backend holds anything not recorded yet: an open group of the bases' side, or held twins.
	virtual bool RowsOpen() const { return false; }
	/// A draw that is not a row: rows after it are not consecutive with the rows before it.
	virtual void RowsOtherDraw() {}
	/// Recounts what is deferred after the backend opened or recorded a group of its own accord.
	void UpdateDeferredCount();
	/// Records the pending rows (GSRowEmitter.h), not what the render-pass scheduler holds: a backend's pass end.
	void FlushDeferredRows();
	virtual void DoBeginDSAsRT(GSTexture* ds, const GSVector4i& drawarea);
	virtual PresentResult DoBeginPresent(bool frame_skip) = 0;

public:
	GSDevice();
	virtual ~GSDevice();

	/// Returns a string containing current adapter in use.
	const std::string& GetName() const { return m_name; }

	/// Why Create() failed, or empty. See m_create_error.
	const std::string& GetCreateError() const { return m_create_error; }

	GSTexture* GetColorClipTexture() const { return m_colclip_rt; }
		
	void SetColorClipTexture(GSTexture* tex) { m_colclip_rt = tex; }

	bool IsDSInRTActive() const { return m_ds_as_rt; }
	/// Create a temporary color clone of depth for depth feedback
	void BeginDSAsRT(GSTexture* ds, const GSVector4i& drawarea)
	{
		FlushDeferredDraws();
		DoBeginDSAsRT(ds, drawarea);
	}
	void EndDSAsRT();

	/// Returns a string representing the specified API.
	static const char* RenderAPIToString(RenderAPI api);

	/// Queues parameter overrides for the RetroArch shader chain. Set from the UI thread,
	/// consumed on the GS thread: a librashader chain is single-threaded, so the UI must
	/// NEVER call libra_*_filter_chain_set_param itself — it leaves the values here and
	/// DoApplyShaderChain applies them just before the frame call.
	///
	/// [params] is a list of "assign this value to this parameter" instructions, NOT a
	/// complete description of the chain's state. Anything absent keeps whatever the chain
	/// already has, which for a freshly created chain is the preset's own initial value.
	/// That is what makes reset work: the UI pushes the initial value explicitly rather
	/// than dropping the entry, because a live chain has no "unset" for us to ask for.
	///
	/// [preset] is the preset the values were read off. It stops a stale push from landing
	/// on the wrong chain — values queued for preset A are ignored once the device has
	/// moved on to preset B, which would otherwise silently apply A's values to B's
	/// same-named parameters.
	static void SetShaderChainParams(std::string preset, std::vector<std::pair<std::string, float>> params);

	/// Asks the backend to try a preset that failed to load once more.
	static void RetryShaderChain();

	/// Copies librashader's message into [message] when the last chain built for [preset] failed.
	static bool GetShaderChainError(const std::string& preset, std::string* message);

	/// Parses the configured fullscreen mode into its components (width * height @ refresh Hz)
	static bool GetRequestedExclusiveFullscreenMode(u32* width, u32* height, float* refresh_rate);

	/// Converts a fullscreen mode to a string.
	static std::string GetFullscreenModeString(u32 width, u32 height, float refresh_rate);

	/// Generates a fixed index buffer for expanding points and sprites. Buffer is assumed to be at least EXPAND_BUFFER_SIZE in size.
	static void GenerateExpansionIndexBuffer(void* buffer);

	// Process copy area for sw blend copies.
	GSVector4i ProcessCopyArea(const GSVector4i& rtsize, const GSVector4i& drawarea);

	/// Reads the specified shader source file.
	static std::optional<std::string> ReadShaderSource(const char* filename);

	/// Returns the maximum number of mipmap levels for a given texture size.
	static int GetMipmapLevelsForSize(int width, int height);

	__fi u64 GetPoolMemoryUsage() const { return m_pool_memory_usage; }
	__fi u32 GetFrame() const { return m_frame; }

	__fi FeatureSupport Features() const { return m_features; }
	__fi u32 GetMaxTextureSize() const { return m_max_texture_size; }
	__fi void SetRuntimeGPUProfile(RuntimeGpuProfile p) { m_runtime_gpu_profile = p; }
	__fi void SetMobileGPUIdentity(const MobileGpuIdentity& identity) { m_mobile_gpu_identity = identity; }
	__fi void SetMobileGSTuning(const MobileGsTuning& tuning) { m_mobile_gs_tuning = tuning; }
	__fi const MobileGsTuning& GetMobileGSTuning() const { return m_mobile_gs_tuning; }
	__fi void SetMobileDriverProfile(const MobileDriverProfile& profile) { m_mobile_driver_profile = profile; }
	__fi const MobileDriverProfile& GetMobileDriverProfile() const { return m_mobile_driver_profile; }
	/// Whether this mitigation is active for this driver. False for every device the database has no
	/// rule for, so untouched hardware keeps its existing behaviour.
	__fi bool UsesMobileDriverWorkaround(DriverWorkaround workaround) const
	{
		return m_mobile_driver_profile.UsesWorkaround(workaround);
	}
	__fi RuntimeGpuProfile GetRuntimeGPUProfile() const { return m_runtime_gpu_profile; }
	__fi bool IsMaliGPUProfile() const { return (m_runtime_gpu_profile == RuntimeGpuProfile::Mali); }
	__fi bool IsAdrenoGPUProfile() const { return (m_runtime_gpu_profile == RuntimeGpuProfile::Adreno); }
	__fi bool IsPowerVRGPUProfile() const { return (m_runtime_gpu_profile == RuntimeGpuProfile::PowerVR); }

	__fi const WindowInfo& GetWindowInfo() const { return m_window_info; }
	__fi s32 GetWindowWidth() const { return static_cast<s32>(m_window_info.surface_width); }
	__fi s32 GetWindowHeight() const { return static_cast<s32>(m_window_info.surface_height); }
	__fi GSVector2i GetWindowSize() const { return GSVector2i(static_cast<s32>(m_window_info.surface_width), static_cast<s32>(m_window_info.surface_height)); }
	// Logical window dimensions for layout: same as GetWindowSize for
	// Rot0/Rot180, swapped for Rot90/Rot270 so callers compute the present
	// rect against a portrait box that the rotation transform then maps onto
	// the landscape swapchain. Use this in callers that produce coordinates
	// later consumed by the rotation-aware Vulkan present path (game draw_rect,
	// ImGui DisplaySize). Other callers (GS Resize, viewport setup) want the
	// raw physical dims and should keep using GetWindowWidth/Height.
	GSVector2i GetPresentationSize() const;

	/// Rotation the swap chain images were created with because the surface asked for it (see
	/// VKSwapChain::GetPreRotation). Invisible to layout: the window size stays in the window's
	/// orientation, and only the final present into the swap chain image applies it.
	virtual DisplayRotation GetSurfacePreRotation() const { return DisplayRotation::Rot0; }

	/// The rotation the final present applies: the user's DisplayRotation followed by the surface
	/// pre-rotation. Both are clockwise quarter turns, so they add.
	DisplayRotation GetPresentRotation() const;
	__fi float GetWindowScale() const { return m_window_info.surface_scale; }
	__fi GSVSyncMode GetVSyncMode() const { return m_vsync_mode; }

	__fi GSTexture* GetCurrent() const { return m_current; }
	/// See m_chain_source. tex is null when the chain did not run on this vsync's frame.
	__fi const ShaderChainSource& GetShaderChainSource() const { return m_chain_source; }
	__fi void ClearShaderChainSource() { m_chain_source = {}; }
	__fi GSTexture* GetMAD() const { return m_mad; }
	
	void Recycle(GSTexture* t);

	/// Returns true if it's an OpenGL-based renderer.
	bool UsesLowerLeftOrigin() const;

	/// Texture/target pool budget. Per-GPU from the mobile GS tuning on Android, the
	/// MAX_POOLED_*/MAX_*_AGE constants elsewhere. From sashkinbro/EmuCoreX.
	u32 GetPoolLimit(bool texture) const;
	u32 GetPoolMaxAge(bool texture) const;

	/// Free ImGui textures before shutdown
	void DestroyImGuiTextures();

	virtual bool Create(GSVSyncMode vsync_mode, bool allow_present_throttle);
	virtual void Destroy();

	/// Returns the graphics API used by this device.
	virtual RenderAPI GetRenderAPI() const = 0;

	/// For a field that will be presented, called ahead of its Merge(). `shown` is what the merge reads. If the pending
	/// commands did not use it, the field's picture was submitted before, and from here to the end of its present the
	/// device may record into commands that it submits ahead of the pending ones. The field is then finished without
	/// those, and the present after it does not wait for them.
	virtual void RecordPresentAhead(GSTexture* const (&shown)[3]) {}

	/// A present that is kept back because the GPU still works on the present before it, or, with frame generation, on the
	/// picture itself.
	bool IsPresentHeld() const { return m_present_held.load(std::memory_order_acquire); }

	/// Makes that present if the GPU has finished the one before, or finishes it within wait_ns. With FOREVER it is
	/// made in any case, and may itself wait for the GPU.
	static constexpr u64 FOREVER = ~0ull;
	virtual void PresentHeld(u64 wait_ns) {}

	/// Whether commands that are recorded and not submitted use this texture.
	virtual bool IsInPendingCommands(const GSTexture* tex) const { return false; }

	/// A paced transfer may defer submission to a pass boundary or the end of queued work.
	virtual void EndPacingChain() {}
	virtual bool HasPendingPacingChain() const { return false; }
	virtual void SubmitPacingChain() {}
	virtual void ResetPacing() {}

	/// Returns true if we have a window we're rendering into.
	virtual bool HasSurface() const = 0;

	/// Destroys the surface we're currently drawing to.
	virtual void DestroySurface() = 0;

	/// Switches to a new window/surface.
	virtual bool UpdateWindow() = 0;

	/// Call when the window size changes externally to recreate any resources.
	virtual void ResizeWindow(u32 new_window_width, u32 new_window_height, float new_window_scale) = 0;

	/// Returns true if exclusive fullscreen is supported.
	virtual bool SupportsExclusiveFullscreen() const = 0;

	/// Returns false if the window was completely occluded. If frame_skip is set, the frame won't be
	/// displayed, but the GPU command queue will still be flushed.
	PresentResult BeginPresent(bool frame_skip)
	{
		FlushDeferredDraws();
		// Assume nothing until the frame is actually composited. Several presents legitimately
		// carry no new game output — see NotePresentHasNewFrame.
		m_present_has_new_frame = false;
		m_present_has_new_picture = false;
		m_present_geometry = {};
		return DoBeginPresent(frame_skip);
	}

	/// Record that the present being built carries a game frame the GS has just produced. Called
	/// from the one place that knows — GSRenderer::VSync, where "there is something to draw" is
	/// already decided as `current && !blank_frame`. Read by the Vulkan backend, which must not
	/// hand frame generation a frame the game never drew.
	///
	/// A pause-menu repaint re-presents the PREVIOUS frame and deliberately does NOT set this: it
	/// goes through PresentCurrentFrame, which draws the same image again. Neither does a blank,
	/// a skipped duplicate, or a boot screen with no GS output yet.
	void NotePresentHasNewFrame() { m_present_has_new_frame = true; }

	/// Record that the present being built shows a picture the game drew since the last present. A field that only
	/// changes the display registers (a game that draws every second field and changes PMODE on every field) presents the
	/// picture before again and does not set this, though it does set NotePresentHasNewFrame.
	void NotePresentHasNewPicture() { m_present_has_new_picture = true; }

	/// How that frame was drawn, recorded with NotePresentHasNewFrame, for frame generation on the
	/// game's own image: it repeats exactly this scaled blit for each generated frame, so it only
	/// does so when [plain] says the present was nothing more (no upscaler or sharpening pass, no
	/// TV shader, no rotation). Otherwise frame generation keeps working on the finished screen.
	void NotePresentGeometry(const GSVector4i& src_rect, const GSVector4& draw_rect, bool linear, bool plain)
	{
		m_present_geometry = {src_rect, draw_rect, linear, plain};
	}

	/// Presents the frame to the display.
	virtual void EndPresent() = 0;

	/// Changes vsync mode for this display.
	virtual void SetVSyncMode(GSVSyncMode mode, bool allow_present_throttle) = 0;

	/// Returns a string of information about the graphics driver being used.
	virtual std::string GetDriverInfo() const = 0;

	/// Fills this device's part of the driver report written beside a GS dump. Runs on the GS
	/// thread. Backends that know more than the base (Vulkan, OpenGL) extend it.
	virtual void CollectDriverReport(GSDriverReport::BackendReport& out) const;

	/// Enables/disables GPU frame timing.
	virtual bool SetGPUTimingEnabled(bool enabled) = 0;

	/// Names the running game, so a device can read the game's shader packs into RAM and build the
	/// pipelines it recorded for that game ahead of their first use. Called on the GS thread when a
	/// renderer opens and on every game change; an empty serial (the software renderer, or no game)
	/// means no game.
	virtual void SetGameIdentity(const std::string& serial, u32 crc) {}

	/// Called on the GS thread just before the on-disk shader caches are cleared: drop in-memory
	/// state the device would otherwise write back outside GSCacheFile's packs (which the clear
	/// empties in place).
	virtual void PrepareShaderCacheClear() {}

	/// Returns the amount of GPU time utilized since the last time this method was called.
	virtual float GetAndResetAccumulatedGPUTime() = 0;

	/// Enables/disables GPU pipeline statistics.
	virtual bool SetGPUPipelineStatisticsEnabled(bool enabled) = 0;

	/// Get the pipeline statistics for the last frame.
	virtual GPUPipelineStatistics GetAndResetAccumulatedGPUPipelineStatistics() = 0;

	/// Enables backend-specific diagnostic counters (e.g. Vulkan acquire/present timing).
	/// Off by default to surface WSI-layer timing in diagnostic tools without paying
	/// the cost on the normal present hot path.
	virtual void EnableExtendedStats(bool enabled) {}

	/// Returns backend-specific diagnostic lines (swapchain config, present/acquire timing, etc).
	/// Each line is a fully-formatted string, ready to print as-is. Default: empty.
	virtual std::vector<std::string> GetExtendedStats() const { return {}; }

	/// Returns true if not enough time has passed for present to not block.
	/// ⚠️ Not a pure query: answering "present" books this frame as the one that was displayed,
	/// so the next call within the same throttle period answers "skip". Ask exactly once per
	/// vsync, at the point the decision is acted on. A second caller — even a diagnostic that
	/// only reads the result — spends the credit and freezes the picture for as long as the
	/// throttle is armed.
	bool ShouldSkipPresentingFrame();

	/// Sleeps to the time the next frame can be displayed.
	void ThrottlePresentation();

	void ClearRenderTarget(GSTexture* t, u32 c);
	void ClearDepth(GSTexture* t, float d);
	bool ProcessClearsBeforeCopy(GSTexture* sTex, GSTexture* dTex, const bool full_copy);
	void InvalidateRenderTarget(GSTexture* t);

	virtual void PushDebugGroup(const char* fmt, ...) = 0;
	virtual void PopDebugGroup() = 0;
	virtual void InsertDebugMessage(DebugMessageCategory category, const char* fmt, ...) = 0;

	/// Per-draw graphics-debugger label, compiled into every build and gated at runtime
	/// on GSConfig.DebugLabels.
	///
	/// Distinct from PushDebugGroup, which is compiled out unless ENABLE_OGL_DEBUG and
	/// additionally requires UseDebugDevice -- and therefore the validation layer, which
	/// makes a capture useless for timing. The GL_* macro family also evaluates its
	/// format arguments at every call site before the emitter can bail, so un-gating it
	/// wholesale would be far too expensive for a release build. This takes a
	/// pre-formatted string and is only reached when labelling is actually on.
	virtual void PushDrawLabel(const std::string_view label) {}
	virtual void PopDrawLabel() {}

	GSTexture::Usage GetDepthStencilUsage() const;

	GSTexture* FetchSurface(GSTexture::Usage usage, int width, int height, int levels, GSTexture::Format format, bool clear, bool prefer_reuse);
	GSTexture* FetchSurface(GSTexture::Usage usage, const GSVector2i& size, int levels, GSTexture::Format format, bool clear, bool prefer_reuse);
	GSTexture* CreateRenderTarget(int w, int h, GSTexture::Format format, bool clear = true, bool prefer_reuse = true);
	GSTexture* CreateRenderTarget(const GSVector2i& size, GSTexture::Format format, bool clear = true, bool prefer_reuse = true);
	GSTexture* CreateFeedbackTarget(int w, int h, GSTexture::Format format, bool clear = true, bool prefer_reuse = true);
	GSTexture* CreateFeedbackTarget(const GSVector2i& size, GSTexture::Format format, bool clear = true, bool prefer_reuse = true);
	/// stencil: the caller draws with stencil on it (see FeatureSupport::stencil_on_request).
	GSTexture* CreateDepthStencil(int w, int h, bool clear = true, bool prefer_reuse = true, bool stencil = false);
	GSTexture* CreateDepthStencil(const GSVector2i& size, bool clear = true, bool prefer_reuse = true, bool stencil = false);

	/// Whether a draw on this depth buffer may use stencil. Without one, DATE makes a temporary that can.
	bool DepthHasStencil(const GSTexture* ds) const
	{
		return m_features.stencil_buffer &&
		       (!ds || !m_features.stencil_on_request || (ds->GetUsage() & GSTexture::Usage::Stencil));
	}

	/// Gives depth kept without stencil (stencil_on_request) a stencil aspect, keeping its contents and object.
	virtual void GiveDepthStencil(GSTexture* ds) {}
	GSTexture* CreateTexture(int w, int h, int mipmap_levels, GSTexture::Format format, bool prefer_reuse = false);
	GSTexture* CreateTexture(const GSVector2i& size, int mipmap_levels, GSTexture::Format format, bool prefer_reuse = false);
	GSTexture* CreateCompatible(GSTexture* tex, bool clear = true, bool prefer_reuse = true);
	GSTexture* CreateCompatible(GSTexture* tex, const GSVector2i& size, bool clear = true, bool prefer_reuse = true);
	GSTexture* CreateCompatible(GSTexture* tex, int w, int h, bool clear = true, bool prefer_reuse = true);

	virtual std::unique_ptr<GSDownloadTexture> CreateDownloadTexture(u32 width, u32 height, GSTexture::Format format) = 0;

	/// A synchronous CPU readback follows: record every queued draw first, so the copy
	/// sees what they wrote.
	void FlushBeforeReadback() { FlushDeferredDraws(); }

	/// A texture to read in place of t: t itself, or a copy counting from 0 if t is a depth buffer with a base
	/// (GSTexture::GetDepthBase). t keeps its base, so that draws after this one still find equal depths equal. Hand the
	/// result to RecyclePlainDepth() after use.
	__fi GSTexture* GetPlainDepth(GSTexture* t)
	{
		return (t && t->GetDepthBase() != 0) ? CopyPlainDepth(t) : t;
	}
	__fi void RecyclePlainDepth(GSTexture* plain, const GSTexture* t)
	{
		if (plain != t) [[unlikely]]
			Recycle(plain);
	}

	/// Makes a depth buffer itself count from 0 again, for a write that knows nothing of the base. Depths drawn before and
	/// after this can differ by a rounding step where they were equal.
	__fi void RemoveDepthBase(GSTexture* t)
	{
		if (t && t->GetDepthBase() != 0) [[unlikely]]
			RemoveDepthBaseImpl(t);
	}

	void CopyRect(GSTexture* sTex, GSTexture* dTex, const GSVector4i& r, u32 destX, u32 destY)
	{
		FlushDeferredDraws();
		GSTexture* const src = MatchDepthBases(sTex, dTex, true);
		DoCopyRect(src, dTex, r, destX, destY);
		RecyclePlainDepth(src, sTex);
	}

	// StretchRect - all options
	void StretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect, ShaderConvertSelector shader, Filter filter);
	void StretchRect(GSTexture* sTex, GSTexture* dTex, const GSVector4& dRect, ShaderConvertSelector shader, Filter filter);
	void StretchRect(GSTexture* sTex, GSTexture* dTex, ShaderConvertSelector shader, Filter filter);
	
	// StretchRect - infer shader based on formats
	void StretchRectAuto(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect, Filter filter,
		u32 src_bpp = 32, u32 dst_bpp = 32);
	void StretchRectAuto(GSTexture* sTex, GSTexture* dTex, const GSVector4& dRect, Filter filter,
		u32 src_bpp = 32, u32 dst_bpp = 32);
	void StretchRectAuto(GSTexture* sTex, GSTexture* dTex, Filter filter, u32 src_bpp = 32, u32 dst_bpp = 32);

	// StretchRect - nearest filter, infer shader based on formats, specify channel mask
	void StretchRectAutoMask(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect, bool red, bool green, bool blue, bool alpha, u32 src_bpp = 32, u32 dst_bpp = 32);
	void StretchRectAutoMask(GSTexture* sTex, GSTexture* dTex, const GSVector4& dRect, bool red, bool green, bool blue, bool alpha, u32 src_bpp = 32, u32 dst_bpp = 32);
	void StretchRectAutoMask(GSTexture* sTex, GSTexture* dTex, bool red, bool green, bool blue, bool alpha, u32 src_bpp = 32, u32 dst_bpp = 32);

	/// Draws sTex to the window at dRect. Between BeginPresent and EndPresent only.
	virtual void PresentRect(GSTexture* sTex, const GSVector4& sRect, const GSVector4& dRect, PresentShader shader, Filter filter) = 0;

	/// Same as doing StretchRect for each item, except tries to batch together rectangles in as few draws as possible.
	/// The provided list should be sorted by texture, the implementations only check if it's the same as the last.
	void DrawMultiStretchRects(const MultiStretchRect* rects, u32 num_rects, GSTexture* dTex, ShaderConvertSelector shader = ShaderConvert::COPY)
	{
		FlushDeferredDraws();
		RemoveDepthBase(dTex);
		for (u32 i = 0; i < num_rects; i++)
		{
			if (rects[i].src->GetDepthBase() != 0) [[unlikely]]
			{
				DrawMultiStretchRectsPlainDepth(rects, num_rects, dTex, shader);
				return;
			}
		}
		DoDrawMultiStretchRects(rects, num_rects, dTex, shader);
	}

	/// Sorts a MultiStretchRect list for optimal batching.
	static void SortMultiStretchRects(MultiStretchRect* rects, u32 num_rects);

	/// Updates a GPU CLUT texture from a source texture.
	void UpdateCLUTTexture(GSTexture* sTex, float sScale, u32 offsetX, u32 offsetY, GSTexture* dTex, u32 dOffset, u32 dSize)
	{
		FlushDeferredDraws();
		GSTexture* const src = GetPlainDepth(sTex);
		DoUpdateCLUTTexture(src, sScale, offsetX, offsetY, dTex, dOffset, dSize);
		RecyclePlainDepth(src, sTex);
	}

	/// Converts a colour format to an indexed format texture.
	void ConvertToIndexedTexture(GSTexture* sTex, float sScale, u32 offsetX, u32 offsetY, u32 SBW, u32 SPSM, GSTexture* dTex, u32 DBW, u32 DPSM)
	{
		FlushDeferredDraws();
		GSTexture* const src = GetPlainDepth(sTex);
		DoConvertToIndexedTexture(src, sScale, offsetX, offsetY, SBW, SPSM, dTex, DBW, DPSM);
		RecyclePlainDepth(src, sTex);
	}

	/// Uses box downsampling to resize a texture.
	void FilteredDownsampleTexture(GSTexture* sTex, GSTexture* dTex, u32 downsample_factor, const GSVector2i& clamp_min, const GSVector4& dRect)
	{
		FlushDeferredDraws();
		GSTexture* const src = GetPlainDepth(sTex);
		DoFilteredDownsampleTexture(src, dTex, downsample_factor, clamp_min, dRect);
		RecyclePlainDepth(src, sTex);
	}

	/// Submits a hardware draw. With the render-pass scheduler active this may hold the
	/// draw back and emit it later, coalesced with other draws to the same target — see
	/// GSPassScheduler. Any device entry point that could observe the result flushes
	/// first, so the deferral is invisible.
	void RenderHW(GSHWDrawConfig& config);

	/// A draw whose state came from the hardware renderer's state table (GSDrawRow.h), with that entry's device cache.
	/// A backend may draw it with less work than RenderHW where nothing about the draw needs more; the default draws
	/// it like any other.
	/// The twin of the base drawn just before it may be held back (GSRowEmitter.h) and recorded when something could
	/// observe it, after later bases on the same targets.
	/// With CoalesceRenderPasses on this is RenderHW, and the render-pass scheduler may hold the draw.
	void DrawRow(GSHWDrawConfig& config, GSRowDeviceCache& cache);



	/// Emits any draws the render-pass scheduler is holding back, in an order that
	/// preserves what every deferred draw would have seen had it run immediately.
	///
	/// This is the load-bearing half of the coalescing design. Deferral is safe only
	/// because *observing* a render target — copying it, sampling it, downsampling it,
	/// presenting it, reading it back — has to go through a GSDevice entry point, and
	/// every one of those entry points calls this first. The virtuals behind them are
	/// protected and named Do*, so a caller cannot reach the backend without passing
	/// through the flush.
	///
	/// Re-entrant by design: emitting a deferred draw calls DoRenderHW, and several
	/// backends call CopyRect on themselves from inside it to clone an RT for a feedback
	/// loop. Re-entry is a no-op rather than recursion.
	///
	/// The queue depth is mirrored here rather than read from the scheduler so that the
	/// overwhelmingly common "nothing queued" case stays one load and one branch, and so
	/// that GSDevice.h - which most of the GS tree includes - does not have to pull in
	/// GSPassScheduler.h.
	__fi void FlushDeferredDraws()
	{
		if (m_deferred_draw_count != 0 && !m_flushing)
			FlushDeferredDrawsImpl();
	}

	/// Narrower form for the entry points that only touch one texture: flushes just when a
	/// queued draw can actually observe it. Texture pooling and deferred-clear bookkeeping
	/// run several times a frame on textures the queue has never heard of, and flushing for
	/// those throws away most of the coalescing.
	__fi void FlushDeferredDrawsFor(const GSTexture* tex)
	{
		if (m_deferred_draw_count != 0 && !m_flushing && DeferredDrawsReference(tex))
			FlushDeferredDrawsImpl();
	}

#if defined(PCSX2_DEBUG) || defined(PCSX2_DEVBUILD)
	/// True when a queued draw can still observe [tex] — i.e. when reaching a backend path
	/// that touches it, without having gone through FlushDeferredDraws() first, would be a
	/// bug. Backends assert on this at their lowest-level "about to touch this texture"
	/// chokepoint; see GSTextureVK::TransitionToLayout for the reasoning.
	__fi bool DeferredDrawsWouldObserve(const GSTexture* tex) const
	{
		return (m_deferred_draw_count != 0 && !m_flushing && DeferredDrawsReference(tex));
	}
#endif

	void ClearCurrent();
	void Merge(GSTexture* sTex[3], GSVector4* sRect, GSVector4* dRect, const MergeTopBand* top_band, const GSVector2i& fs, const GSRegPMODE& PMODE, const GSRegEXTBUF& EXTBUF, u32 c);
	/// `top_pad` is the device rows of the merge target that were not drawn for this field, because
	/// the merge offset that field's picture down by a native line: they start where the circuit's
	/// display rect starts, not necessarily at row 0.
	/// line_rows and line_origin: device rows per native line and the device row native line 0 starts
	/// at, for the comb pass (mode 4), which works in native lines.
	void Interlace(const GSVector2i& ds, int field, int mode, float yoffset, const GSFieldPadRows& top_pad,
		float line_rows = 1.0f, float line_origin = 0.0f);
	void FXAA();
	void ShadeBoost();
	/// Runs the configured RetroArch (.slangp) shader chain over m_current, after
	/// ShadeBoost/FXAA, rendering at `output_size` — the frame's ON-SCREEN size, so shaders
	/// that generate detail per output pixel (CRT scanlines above all) run at display pixel
	/// density instead of being generated at internal res and smeared by the presenter's
	/// upscale. Pass the aspect-corrected draw rect, NOT the raw window: librashader maps the
	/// whole input to the whole viewport, so a mismatched aspect stretches the picture.
	/// Returns true if the chain ran and m_current now points at the shaded target. The chain
	/// itself lives in DoApplyShaderChain, which only librashader-capable backends override.
	bool ApplyShaderChain(const GSVector2i& output_size);
	void Resize(int width, int height);

	void CAS(GSTexture*& tex, GSVector4i& src_rect, GSVector4& src_uv, const GSVector4& draw_rect, bool sharpen_only);

	/// Upscales the merged display texture with MetalFX to the draw-rect size times
	/// GSConfig.MetalFXQuality, and points tex/src_rect at the result. src_uv stays right, as the
	/// whole texture is scaled. Returns false, changing nothing, when tex is not smaller than that.
	bool MetalFXUpscale(GSTexture*& tex, GSVector4i& src_rect, const GSVector4& draw_rect);

	/// Upscales to the draw-rect size via FSR1's two compute passes, rewriting tex/src_rect/src_uv like CAS().
	void FSR1Upscale(GSTexture*& tex, GSVector4i& src_rect, GSVector4& src_uv, const GSVector4& draw_rect);

	/// Same contract again, via SGSR's single compute pass. Cheaper than FSR1 on mobile, which is
	/// the point of having it: SGSR was designed for Adreno, FSR1's two passes were not.
	void SGSRUpscale(GSTexture*& tex, GSVector4i& src_rect, GSVector4& src_uv, const GSVector4& draw_rect,
		bool edge_direction);

	/// Remote play (GSRemotePlay.h), once per presented vsync, before the present opens. While remote
	/// play runs: draws src's src_uv part into the stream's frame at area (x, y, width, height, as
	/// fractions of the frame, black around it), or a black frame for a null src, and hands it over.
	/// Otherwise: lets go of whatever an earlier capture allocated. A renderer that cannot capture
	/// keeps this no-op and never sets GSRemotePlay::g_renderer_captures.
	virtual void RemotePlayVSync(GSTexture* src, const GSVector4& src_uv, const GSVector4& area) {}

	bool ResizeRenderTarget(GSTexture** t, int w, int h, bool preserve_contents, bool recycle);

	void AgePool();
	void AgePoolAfterPresentCapSkip();
	void PurgePool();

	__fi static constexpr bool IsDualSourceBlendFactor(u8 factor)
	{
		return (factor == SRC1_ALPHA || factor == INV_SRC1_ALPHA || factor == SRC1_COLOR || factor == INV_SRC1_COLOR);
	}
	__fi static constexpr bool IsConstantBlendFactor(u16 factor)
	{
		return (factor == CONST_COLOR || factor == INV_CONST_COLOR);
	}

	// Convert the GS blend equations to HW blend factors/ops
	// Index is computed as ((((A * 3 + B) * 3) + C) * 3) + D. A, B, C, D taken from ALPHA register.
	__ri static HWBlend GetBlend(u32 index) { return m_blendMap[index]; }
	__ri static u16 GetBlendFlags(u32 index) { return m_blendMap[index].flags; }
};

template <>
struct std::hash<GSHWDrawConfig::PSSelector> : public GSHWDrawConfig::PSSelectorHash {};

extern std::unique_ptr<GSDevice> g_gs_device;

// Draw-config stringifiers, shared between the per-draw config dump and the draw log.
const char* GSGetTopologyName(GSHWDrawConfig::Topology topology);
const char* GSGetTexHazardName(u32 tex_hazard);
const char* GSGetDestinationAlphaModeName(GSHWDrawConfig::DestinationAlphaMode datm);
