// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSVector.h"
#include "GS/Renderers/Common/GSVertex.h"

#include <algorithm>
#include <cfloat>
#include <cstdint>

namespace GSVertexBounds
{

	struct Acc
	{
		GSVector4i pmin, pmax;
		GSVector4 tmin, tmax;
		GSVector4i tnan;
		GSVector4i cmin, cmax;
	};

	struct Result
	{
		GSVector4 min_p, max_p, min_t, max_t;
		GSVector4i min_c, max_c;
		u32 nan_value = 0;
		bool write_nan = false;
	};

	__forceinline void Reset(Acc& a, bool tme, bool fst)
	{
		(void)tme;
		(void)fst;
		a.pmin = GSVector4i::xffffffff();
		a.pmax = GSVector4i::zero();
		a.tmin = GSVector4::cxpr(FLT_MAX);
		a.tmax = GSVector4::cxpr(-FLT_MAX);
		a.tnan = GSVector4i::zero();
		a.cmin = GSVector4i::xffffffff();
		a.cmax = GSVector4i::zero();
	}

	// needs proper testing
	__forceinline void AccumVertex(Acc& a, const GSVertex& v, bool tme, bool fst, bool accumulate_color)
	{
		if (accumulate_color)
		{
			const GSVector4i c = GSVector4i::load(static_cast<int>(v.RGBAQ.U32[0]));
			a.cmin = a.cmin.min_u8(c);
			a.cmax = a.cmax.max_u8(c);
		}

		if (tme)
		{
			if (!fst)
			{
				const GSVector4 stq = GSVector4::cast(GSVector4i(v.m[0]));
				const GSVector4 q = stq.wwww();
				const GSVector4 st = stq.xyxy(stq) / q;
				const GSVector4 stq_div = st.xyww(stq);
				const GSVector4i nan = GSVector4i::cast(stq_div != stq_div);
				a.tmin = a.tmin.blend32(a.tmin.min(stq_div), GSVector4::cast(~nan));
				a.tmax = a.tmax.blend32(a.tmax.max(stq_div), GSVector4::cast(~nan));
				a.tnan |= nan;
			}
			else
			{
				const GSVector4i uv(v.m[1]);
				const GSVector4 st = GSVector4(uv.uph16()).xyxy();
				a.tmin = a.tmin.min(st);
				a.tmax = a.tmax.max(st);
			}
		}

		const GSVector4i xyzf(v.m[1]);
		const GSVector4i xy = xyzf.upl16();
		const GSVector4i zf = xyzf.ywyw();
		const GSVector4i p = xy.blend32<0xc>(zf);
		a.pmin = a.pmin.min_u32(p);
		a.pmax = a.pmax.max_u32(p);
	}

	// needs proper testing
	__forceinline void Finish(const Acc& a, bool tme, bool fst, bool color, const GSVector4i& xyoffset, u32 tw, u32 th, Result& out)
	{
		out.write_nan = false;
		out.nan_value = 0;

		const GSVector4 o(xyoffset);
		const GSVector4 s(1.0f / 16, 1.0f / 16, 2.0f, 1.0f);

		out.min_p = (GSVector4(a.pmin) - o) * s;
		out.max_p = (GSVector4(a.pmax) - o) * s;

		out.min_p = out.min_p.insert32<0, 2>(GSVector4::load(static_cast<float>(static_cast<u32>(a.pmin.extract32<2>()))));
		out.max_p = out.max_p.insert32<0, 2>(GSVector4::load(static_cast<float>(static_cast<u32>(a.pmax.extract32<2>()))));

		if (tme)
		{
			if (fst)
			{
				const GSVector4 sc = GSVector4(1.0f / 16, 1.0f).xxyy();
				out.min_t = a.tmin * sc;
				out.max_t = a.tmax * sc;
			}
			else
			{
				const GSVector4 sc = GSVector4(1 << static_cast<int>(tw), 1 << static_cast<int>(th), 1, 1);
				out.min_t = a.tmin * sc;
				out.max_t = a.tmax * sc;
				out.nan_value = static_cast<u32>(a.tnan.mask()) & ~4u;
				out.write_nan = true;
			}
		}
		else
		{
			out.min_t = GSVector4::zero();
			out.max_t = GSVector4::zero();
			out.nan_value = 0;
			out.write_nan = true;
		}

		if (color)
		{
			out.min_c = a.cmin.u8to32();
			out.max_c = a.cmax.u8to32();
		}
		else
		{
			out.min_c = GSVector4i::zero();
			out.max_c = GSVector4i::zero();
		}
	}

	__forceinline bool CoversIndices(u32 watermark, const u16* index, int count)
	{
		for (int i = 0; i < count; i++)
		{
			if (index[i] >= watermark)
				return false;
		}
		return true;
	}

	// needs proper testing
	__forceinline void FoldNewIndices(Acc& acc, u32& watermark, bool& valid, const GSVertex* verts, const u16* idx,
		u32 begin, u32 end, bool tme, bool fst, bool iip)
	{
		if (end < begin + 3)
			return;

		if (begin == 0)
		{
			Reset(acc, tme, fst);
			valid = true;
			watermark = 0;
		}

		if (!valid)
			return;

		for (u32 i = begin; i + 2 < end; i += 3)
		{
			const u32 i0 = idx[i];
			const u32 i1 = idx[i + 1];
			const u32 i2 = idx[i + 2];
			if (i0 >= watermark)
				AccumVertex(acc, verts[i0], tme, fst, iip);
			if (i1 >= watermark)
				AccumVertex(acc, verts[i1], tme, fst, iip);
			if (i2 >= watermark)
				AccumVertex(acc, verts[i2], tme, fst, true);
			const u32 last = std::max(i0, std::max(i1, i2));
			watermark = std::max(watermark, last + 1);
		}
	}

} // namespace GSVertexBounds
