// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GSVertexTrace.h"
#include "GS/GSUtil.h"
#include "GS/GSState.h"

#include "common/Console.h"

#include <cstring>

GSVertexTrace::GSVertexTrace(const GSState* state)
	: m_state(state)
{
	MULTI_ISA_SELECT(GSVertexTracePopulateFunctions)(*this);
}

void GSVertexTrace::Update(const void* vertex, const u16* index, int v_count, int i_count, GS_PRIM_CLASS primclass)
{
	if (i_count == 0)
		return;

	m_primclass = primclass;

	const u32 iip = m_state->PRIM->IIP;
	const u32 tme = m_state->PRIM->TME;
	const u32 fst = m_state->PRIM->FST;
	const u32 color = !(m_state->PRIM->TME && m_state->m_context->TEX0.TFX == TFX_DECAL && m_state->m_context->TEX0.TCC);

#if GS_KICK_FUSED_BOUNDS
	bool fused_ok = false;
	GSVertexBounds::Result fused{};
	if (primclass == GS_TRIANGLE_CLASS && m_state->PRIM->PRIM != GS_TRIANGLEFAN)
	{
		const GSState::GSVertexBuff* vb = m_state->m_vertex;
		const bool tme_b = tme != 0;
		const bool fst_b = tme_b && (fst != 0);
		const bool iip_b = iip != 0;
		const bool color_b = color != 0;
		if (vb->fmm_valid && vb->fmm_tme == static_cast<u8>(tme_b) && vb->fmm_fst == static_cast<u8>(fst_b) &&
			vb->fmm_iip == static_cast<u8>(iip_b) && vb->fmm_color == static_cast<u8>(color_b) &&
			GSVertexBounds::CoversIndices(vb->fmm_watermark, index, i_count))
		{
			// needs proper testing
			GSVertexBounds::Finish(vb->fmm_acc, tme_b, fst_b, color_b,
				static_cast<GSVector4i>(m_state->m_context->XYOFFSET),
				m_state->m_context->TEX0.TW, m_state->m_context->TEX0.TH, fused);
			fused_ok = true;
		}
	}
#if GS_KICK_VERIFY
	{
		GSState* st = const_cast<GSState*>(m_state);
		const u32 nan_before = nan.value;
		m_fmm[color][fst][tme][iip][primclass](*this, vertex, index, i_count);
		if (!fused_ok)
		{
			st->m_kv.fused_fallback++;
		}
		else
		{
			const bool same_p = memcmp(&m_min.p, &fused.min_p, sizeof(GSVector4)) == 0 &&
			                    memcmp(&m_max.p, &fused.max_p, sizeof(GSVector4)) == 0;
			const bool same_t = memcmp(&m_min.t, &fused.min_t, sizeof(GSVector4)) == 0 &&
			                    memcmp(&m_max.t, &fused.max_t, sizeof(GSVector4)) == 0;
			const bool same_c = memcmp(&m_min.c, &fused.min_c, sizeof(GSVector4i)) == 0 &&
			                    memcmp(&m_max.c, &fused.max_c, sizeof(GSVector4i)) == 0;
			const bool same_nan = fused.write_nan ? (nan.value == fused.nan_value) : (nan.value == nan_before);
			if (same_p && same_t && same_c && same_nan)
				st->m_kv.fused_used++;
			else
				st->m_kv.fused_mismatch++;
		}
	}
#else
	if (fused_ok)
	{
		m_min.p = fused.min_p;
		m_max.p = fused.max_p;
		m_min.t = fused.min_t;
		m_max.t = fused.max_t;
		m_min.c = fused.min_c;
		m_max.c = fused.max_c;
		if (fused.write_nan)
			nan.value = fused.nan_value;
	}
	else
	{
		m_fmm[color][fst][tme][iip][primclass](*this, vertex, index, i_count);
	}
#endif
#else
	m_fmm[color][fst][tme][iip][primclass](*this, vertex, index, i_count);
#endif

	// Potential float overflow detected. Better uses the slower division instead
	// Note: If Q is too big, 1/Q will end up as 0. 1e30 is a random number
	// that feel big enough.
	if (!fst && !m_accurate_stq && m_min.t.z > 1e30)
	{
		Console.Warning("Vertex Trace: float overflow detected ! min %e max %e", m_min.t.z, m_max.t.z);
		m_accurate_stq = true;
	}

	// AA1: Set alpha min max to coverage 128 when there is no alpha blending.
	if (!m_state->PRIM->ABE && m_state->PRIM->AA1 && (m_primclass == GS_LINE_CLASS || m_primclass == GS_TRIANGLE_CLASS))
	{
		m_min.c.a = 128;
		m_max.c.a = 128;
	}

	m_eq.value = (m_min.c == m_max.c).mask() | ((m_min.p == m_max.p).mask() << 16) | ((m_min.t == m_max.t).mask() << 20);

	m_alpha.valid = false;

	// I'm not sure of the cost. In doubt let's do it only when depth is enabled
	if (m_state->m_context->TEST.ZTE == 1 && m_state->m_context->TEST.ZTST > ZTST_ALWAYS)
	{
		CorrectDepthTrace(vertex, v_count);
	}

	if (tme)
	{
		const GIFRegTEX1& TEX1 = m_state->m_context->TEX1;

		m_filter.mmag = TEX1.IsMagLinear();
		m_filter.mmin = TEX1.IsMinLinear();

		if (TEX1.MXL == 0) // MXL == 0 => MMIN ignored, tested it on ps2
		{
			m_filter.linear = m_filter.mmag;
		}
		else
		{
			const float K = static_cast<float>(TEX1.K) / 16;

			if (TEX1.LCM == 0 && m_state->PRIM->FST == 0) // FST == 1 => Q is not interpolated
			{
				// LOD = log2(1/|Q|) * (1 << L) + K

				GSVector4::storel(&m_lod, m_max.t.uph(m_min.t).log2(3).neg() * static_cast<float>(1 << TEX1.L) + K);

				if (m_lod.x > m_lod.y)
				{
					const float tmp = m_lod.x;
					m_lod.x = m_lod.y;
					m_lod.y = tmp;
				}
			}
			else
			{
				m_lod.x = K;
				m_lod.y = K;
			}

			if (m_lod.y <= 0)
			{
				m_filter.linear = m_filter.mmag;
			}
			else if (m_lod.x > 0)
			{
				m_filter.linear = m_filter.mmin;
			}
			else
			{
				m_filter.linear = m_filter.mmag | m_filter.mmin;
			}
		}

		switch (GSConfig.TextureFiltering)
		{
			case BiFiltering::Nearest:
				m_filter.opt_linear = 0;
				break;

			case BiFiltering::Forced_But_Sprite:
				// Special case to reduce the number of glitch when upscaling is enabled
				m_filter.opt_linear = (m_primclass == GS_SPRITE_CLASS) ? m_filter.linear : 1;
				break;

			case BiFiltering::Forced:
				m_filter.opt_linear = 1;
				break;

			case BiFiltering::PS2:
			default:
				m_filter.opt_linear = m_filter.linear;
				break;
		}
	}
}

void GSVertexTrace::CorrectDepthTrace(const void* vertex, int count)
{
	if (m_eq.z == 0)
		return;

	// FindMinMax isn't accurate for the depth value. Lsb bit is always 0.
	// The code below will check that depth value is really constant
	// and will update m_min/m_max/m_eq accordingly
	//
	// Really impact Xenosaga3
	//
	// Hopefully function is barely called so AVX/SSE will be useless here


	const GSVertex* RESTRICT v = (GSVertex*)vertex;

	const int sprite_step = (m_primclass == GS_SPRITE_CLASS) ? 1 : 0;

	u32 z = v[sprite_step].XYZ.Z;

	if (z & 1)
	{
		// Check that first bit is always 1
		for (int i = sprite_step; i < count; i += (sprite_step + 1))
		{
			z &= v[i].XYZ.Z;
		}
	}
	else
	{
		// Check that first bit is always 0
		for (int i = sprite_step; i < count; i += (sprite_step + 1))
		{
			z |= v[i].XYZ.Z;
		}
	}

	if (z == v[sprite_step].XYZ.Z)
	{
		m_eq.z = 1;
	}
	else
	{
		m_eq.z = 0;
	}
}
