// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GS.h"
#include "GS/GSState.h"
#include "GS/GSUtil.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace
{

	struct Vert
	{
		u16 x;
		u16 y;
		float s;
		float t;
		float q;
		u8 r;
		u8 g;
		u8 b;
		u8 a;
		u32 z;
		u8 f;
	};

	struct VertexTraceSnap
	{
		GS_PRIM_CLASS primclass = GS_INVALID_CLASS;
		GSVertexTrace::Vertex min{};
		GSVertexTrace::Vertex max{};
		u32 eq = 0;
		u32 nan = 0;
		bool accurate_stq = false;
		u32 filter_mmag = 0;
		u32 filter_mmin = 0;
		u32 filter_linear = 0;
		u32 filter_opt_linear = 0;
		GSVector2 lod{};
		bool alpha_valid = false;
	};

	bool TracesEqual(const VertexTraceSnap& a, const VertexTraceSnap& b)
	{
		if (a.primclass != b.primclass)
			return false;
		if (std::memcmp(&a.min, &b.min, sizeof(GSVertexTrace::Vertex)) != 0)
			return false;
		if (std::memcmp(&a.max, &b.max, sizeof(GSVertexTrace::Vertex)) != 0)
			return false;
		if (a.eq != b.eq)
			return false;
		if (a.nan != b.nan)
			return false;
		if (a.accurate_stq != b.accurate_stq)
			return false;
		if (a.filter_mmag != b.filter_mmag || a.filter_mmin != b.filter_mmin ||
			a.filter_linear != b.filter_linear || a.filter_opt_linear != b.filter_opt_linear)
		{
			return false;
		}
		if (std::memcmp(&a.lod, &b.lod, sizeof(GSVector2)) != 0)
			return false;
		if (a.alpha_valid != b.alpha_valid)
			return false;
		return true;
	}

	// KickVerifyFields plus m_prev_env. See KickVerifyCapture at GSState.cpp:2154.
	struct KickSnap
	{
		u32 head = 0;
		u32 tail = 0;
		u32 next = 0;
		u32 xy_tail = 0;
		GSVector4i xy[4]{};
		GSVector4i xyhead{};
		u32 idx_tail = 0;
		GSVertex v{};
		float q = 1.0f;
		GSVector4i temp_draw_rect{};
		u32 dirty_gs_regs = 0;
		int backed_up_ctx = 0;
		u32 texflush_flag = 0;
		GSDrawingEnvironment prev_env{};
	};

	struct DrawRecord
	{
		GS_PRIM_CLASS primclass = GS_INVALID_CLASS;
		GSState::GSFlushReason flush_reason = GSState::UNKNOWN;
		u32 index_tail = 0;
		std::vector<u16> indices;
		std::vector<GSVertex> vertices;
		VertexTraceSnap vt;
		VertexTraceSnap vt_scan;
		KickSnap kick;
		bool fmm_valid = false;
		bool covers_indices = false;
		bool fused_would_take = false;
		bool fused_matched_scan = false;
		bool restore_ok = false;
	};

	struct BufferTail
	{
		u32 vertex_head = 0;
		u32 vertex_tail = 0;
		u32 vertex_next = 0;
		u32 index_tail = 0;
		std::vector<GSVertex> leftover;
	};

	class RecordingRenderer final : public GSState
	{
	public:
		std::vector<DrawRecord> draws;
		alignas(64) GSPrivRegSet regs{};

		RecordingRenderer()
		{
			SetRegsMem(reinterpret_cast<u8*>(&regs));
		}

		VertexTraceSnap CaptureTrace() const
		{
			VertexTraceSnap snap;
			snap.primclass = m_vt.m_primclass;
			snap.min = m_vt.m_min;
			snap.max = m_vt.m_max;
			snap.eq = m_vt.m_eq.value;
			snap.nan = m_vt.nan.value;
			snap.accurate_stq = m_vt.m_accurate_stq;
			snap.filter_mmag = m_vt.m_filter.mmag;
			snap.filter_mmin = m_vt.m_filter.mmin;
			snap.filter_linear = m_vt.m_filter.linear;
			snap.filter_opt_linear = m_vt.m_filter.opt_linear;
			snap.lod = m_vt.m_lod;
			snap.alpha_valid = m_vt.m_alpha.valid;
			return snap;
		}

		KickSnap CaptureKick() const
		{
			KickSnap snap;
			snap.head = m_vertex->head;
			snap.tail = m_vertex->tail;
			snap.next = m_vertex->next;
			snap.xy_tail = m_vertex->xy_tail;
			for (int i = 0; i < 4; i++)
				snap.xy[i] = m_vertex->xy[i];
			snap.xyhead = m_vertex->xyhead;
			snap.idx_tail = m_index->tail;
			snap.v = m_v;
			snap.q = m_q;
			snap.temp_draw_rect = temp_draw_rect;
			snap.dirty_gs_regs = m_dirty_gs_regs;
			snap.backed_up_ctx = m_backed_up_ctx;
			snap.texflush_flag = m_texflush_flag ? 1u : 0u;
			std::memcpy(&snap.prev_env, &m_prev_env, sizeof(m_prev_env));
			return snap;
		}

		bool CoversCurrentIndices() const
		{
#if GS_KICK_FUSED_BOUNDS
			return GSVertexBounds::CoversIndices(
				m_vertex->fmm_watermark, m_index->buff, static_cast<int>(m_index->tail));
#else
			return false;
#endif
		}

		bool WouldTakeFusedBranch() const
		{
#if GS_KICK_FUSED_BOUNDS
			const GS_PRIM_CLASS primclass = GSUtil::GetPrimClass(PRIM->PRIM);
			if (primclass != GS_TRIANGLE_CLASS || PRIM->PRIM == GS_TRIANGLEFAN)
				return false;
			const u32 iip = PRIM->IIP;
			const u32 tme = PRIM->TME;
			const u32 fst = PRIM->FST;
			const u32 color = !(PRIM->TME && m_context->TEX0.TFX == TFX_DECAL && m_context->TEX0.TCC);
			const bool tme_b = tme != 0;
			const bool fst_b = tme_b && (fst != 0);
			const bool iip_b = iip != 0;
			const bool color_b = color != 0;
			if (!m_vertex->fmm_valid || m_vertex->fmm_tme != static_cast<u8>(tme_b) ||
				m_vertex->fmm_fst != static_cast<u8>(fst_b) || m_vertex->fmm_iip != static_cast<u8>(iip_b) ||
				m_vertex->fmm_color != static_cast<u8>(color_b))
			{
				return false;
			}
			return CoversCurrentIndices();
#else
			return false;
#endif
		}

		void Draw() override
		{
			DrawRecord rec;
			rec.primclass = GSUtil::GetPrimClass(PRIM->PRIM);
			rec.flush_reason = m_state_flush_reason;
			rec.index_tail = m_index->tail;
			rec.indices.assign(m_index->buff, m_index->buff + m_index->tail);
			rec.vertices.resize(m_index->tail);
			for (u32 i = 0; i < m_index->tail; i++)
				rec.vertices[i] = m_vertex->buff[m_index->buff[i]];
			rec.kick = CaptureKick();
#if GS_KICK_FUSED_BOUNDS
			rec.fmm_valid = m_vertex->fmm_valid;
			rec.covers_indices = CoversCurrentIndices();
#endif
			rec.fused_would_take = WouldTakeFusedBranch();
			rec.vt = CaptureTrace();
#if GS_KICK_FUSED_BOUNDS
			const bool saved_fmm_valid = m_vertex->fmm_valid;
			m_vertex->fmm_valid = false;
			m_vt.Update(m_vertex->buff, m_index->buff, m_vertex->tail, m_index->tail, GSUtil::GetPrimClass(PRIM->PRIM));
			rec.vt_scan = CaptureTrace();
			m_vertex->fmm_valid = saved_fmm_valid;
			m_vt.Update(m_vertex->buff, m_index->buff, m_vertex->tail, m_index->tail, GSUtil::GetPrimClass(PRIM->PRIM));
			rec.restore_ok = TracesEqual(CaptureTrace(), rec.vt);
#else
			rec.vt_scan = rec.vt;
			rec.restore_ok = true;
#endif
			rec.fused_matched_scan = rec.fused_would_take && TracesEqual(rec.vt, rec.vt_scan);
			draws.push_back(std::move(rec));
		}

		BufferTail CaptureTail() const
		{
			BufferTail tail;
			tail.vertex_head = m_vertex->head;
			tail.vertex_tail = m_vertex->tail;
			tail.vertex_next = m_vertex->next;
			tail.index_tail = m_index->tail;
			if (m_vertex->tail > 0)
				tail.leftover.assign(m_vertex->buff, m_vertex->buff + m_vertex->tail);
			return tail;
		}
	};

	void AppendAD(std::vector<GIFPackedReg>& pkt, u8 addr, u64 data)
	{
		GIFPackedReg r{};
		r.A_D.DATA = data;
		r.A_D.ADDR = addr;
		pkt.push_back(r);
	}

	void AppendADReg(std::vector<GIFPackedReg>& pkt, u8 addr, const GIFReg& reg)
	{
		AppendAD(pkt, addr, reg.U64);
	}

	GIFPackedReg MakePackedTag(u32 nloop, u32 nreg, u64 regs, bool pre, u32 prim, bool eop)
	{
		GIFPackedReg slot{};
		auto* tag = reinterpret_cast<GIFTag*>(&slot);
		tag->NLOOP = nloop;
		tag->EOP = eop ? 1 : 0;
		tag->PRE = pre ? 1 : 0;
		tag->PRIM = prim;
		tag->FLG = GIF_FLG_PACKED;
		tag->NREG = nreg;
		tag->REGS = regs;
		return slot;
	}

	u32 PrimBits(u32 prim)
	{
		return prim | (1u << 3) | (1u << 4);
	}

	std::vector<GIFPackedReg> MakeSetupPacket(u32 prim)
	{
		std::vector<GIFPackedReg> pkt;
		pkt.push_back(MakePackedTag(9, 1, 0xe, false, 0, true));

		GIFReg prmodecont{};
		prmodecont.PRMODECONT.AC = 1;
		AppendADReg(pkt, GIF_A_D_REG_PRMODECONT, prmodecont);

		GIFReg primreg{};
		primreg.PRIM.PRIM = prim;
		primreg.PRIM.IIP = 1;
		primreg.PRIM.TME = 1;
		primreg.PRIM.FST = 0;
		AppendADReg(pkt, GIF_A_D_REG_PRIM, primreg);

		GIFReg frame{};
		frame.FRAME.FBP = 0;
		frame.FRAME.FBW = 10;
		frame.FRAME.PSM = PSMCT32;
		frame.FRAME.FBMSK = 0;
		AppendADReg(pkt, GIF_A_D_REG_FRAME_1, frame);

		GIFReg zbuf{};
		zbuf.ZBUF.ZBP = 10;
		zbuf.ZBUF.PSM = PSMZ32;
		zbuf.ZBUF.ZMSK = 1;
		AppendADReg(pkt, GIF_A_D_REG_ZBUF_1, zbuf);

		GIFReg tex0{};
		tex0.TEX0.TBP0 = 0;
		tex0.TEX0.TBW = 10;
		tex0.TEX0.PSM = PSMCT32;
		tex0.TEX0.TW = 8;
		tex0.TEX0.TH = 8;
		tex0.TEX0.TCC = 1;
		tex0.TEX0.TFX = TFX_MODULATE;
		AppendADReg(pkt, GIF_A_D_REG_TEX0_1, tex0);

		GIFReg tex1{};
		AppendADReg(pkt, GIF_A_D_REG_TEX1_1, tex1);

		GIFReg xyoff{};
		AppendADReg(pkt, GIF_A_D_REG_XYOFFSET_1, xyoff);

		GIFReg scissor{};
		scissor.SCISSOR.SCAX0 = 0;
		scissor.SCISSOR.SCAX1 = 1023;
		scissor.SCISSOR.SCAY0 = 0;
		scissor.SCISSOR.SCAY1 = 1023;
		AppendADReg(pkt, GIF_A_D_REG_SCISSOR_1, scissor);

		GIFReg test{};
		AppendADReg(pkt, GIF_A_D_REG_TEST_1, test);

		return pkt;
	}

	std::vector<Vert> MakeVertices(u32 prim, u32 count)
	{
		std::vector<Vert> verts(count);
		constexpr float tex_size = 256.0f;
		for (u32 i = 0; i < count; i++)
		{
			Vert& v = verts[i];
			const bool cull = (i % 17u) == 16u;
			u32 px = 0;
			u32 py = 0;
			if (prim == GS_SPRITE)
			{
				const u32 sprite = i / 2;
				const u32 corner = i & 1u;
				px = (sprite * 8u) % 192u + corner * 32u;
				py = corner * 40u;
			}
			else if (prim == GS_TRIANGLELIST)
			{
				const u32 tri = i / 3;
				const u32 corner = i % 3;
				px = (tri * 8u) % 192u + (corner == 1 ? 24u : (corner == 2 ? 12u : 0u));
				py = corner == 2 ? 40u : 0u;
			}
			else if (prim == GS_TRIANGLEFAN)
			{
				if (i == 0)
				{
					px = 32;
					py = 24;
				}
				else
				{
					px = (i * 8u) % 192u;
					py = (i & 1u) ? 48u : 0u;
				}
			}
			else
			{
				px = (i * 8u) % 192u;
				py = (i & 1u) ? 48u : 0u;
			}

			if (cull)
				px = 2000;

			v.x = static_cast<u16>(px << 4);
			v.y = static_cast<u16>(py << 4);
			v.s = static_cast<float>(px) / tex_size;
			v.t = static_cast<float>(py) / tex_size;
			v.q = 1.0f;
			v.r = 0x80;
			v.g = 0x40;
			v.b = 0x20;
			v.a = 0x80;
			v.z = i + 1;
			v.f = 0;
		}
		return verts;
	}

	std::vector<GIFPackedReg> MakePackedVertexPacket(u32 prim, const std::vector<Vert>& verts)
	{
		std::vector<GIFPackedReg> pkt;
		pkt.push_back(MakePackedTag(static_cast<u32>(verts.size()), 3, 0x412, true, PrimBits(prim), true));
		for (const Vert& v : verts)
		{
			GIFPackedReg stq{};
			stq.STQ.S = v.s;
			stq.STQ.T = v.t;
			stq.STQ.Q = v.q;
			pkt.push_back(stq);

			GIFPackedReg rgba{};
			rgba.RGBA.R = v.r;
			rgba.RGBA.G = v.g;
			rgba.RGBA.B = v.b;
			rgba.RGBA.A = v.a;
			pkt.push_back(rgba);

			GIFPackedReg xyz{};
			xyz.XYZF2.X = v.x;
			xyz.XYZF2.Y = v.y;
			xyz.XYZF2.Z = v.z;
			xyz.XYZF2.F = v.f;
			xyz.XYZF2.ADC = 0;
			pkt.push_back(xyz);
		}
		return pkt;
	}

	std::vector<GIFPackedReg> MakeScalarVertexPacket(u32 prim, const std::vector<Vert>& verts)
	{
		std::vector<GIFPackedReg> pkt;
		const u32 nloop = static_cast<u32>(verts.size() * 3);
		pkt.push_back(MakePackedTag(nloop, 1, 0xe, true, PrimBits(prim), true));
		for (const Vert& v : verts)
		{
			GIFReg st{};
			st.ST.S = v.s;
			st.ST.T = v.t;
			AppendADReg(pkt, GIF_A_D_REG_ST, st);

			GIFReg rgbaq{};
			rgbaq.RGBAQ.R = v.r;
			rgbaq.RGBAQ.G = v.g;
			rgbaq.RGBAQ.B = v.b;
			rgbaq.RGBAQ.A = v.a;
			rgbaq.RGBAQ.Q = v.q;
			AppendADReg(pkt, GIF_A_D_REG_RGBAQ, rgbaq);

			GIFReg xyzf{};
			xyzf.XYZF.X = v.x;
			xyzf.XYZF.Y = v.y;
			xyzf.XYZF.Z = v.z;
			xyzf.XYZF.F = v.f;
			AppendADReg(pkt, GIF_A_D_REG_XYZF2, xyzf);
		}
		return pkt;
	}

	void TransferPacket(GSState& gs, const std::vector<GIFPackedReg>& pkt)
	{
		gs.Transfer<3>(reinterpret_cast<const u8*>(pkt.data()), static_cast<u32>(pkt.size()));
	}

	void ConfigureGS(GSHWAutoFlushLevel level)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		GSConfig.UserHacks_AutoFlush = level;
		GSConfig.UserHacks_DrawBuffering = false;
		GSConfig.AutoFlushSW = false;
	}

	bool DrawsEqual(const std::vector<DrawRecord>& a, const std::vector<DrawRecord>& b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); i++)
		{
			if (a[i].primclass != b[i].primclass)
				return false;
			if (a[i].flush_reason != b[i].flush_reason)
				return false;
			if (a[i].index_tail != b[i].index_tail)
				return false;
			if (a[i].indices != b[i].indices)
				return false;
			if (a[i].vertices.size() != b[i].vertices.size())
				return false;
			for (size_t v = 0; v < a[i].vertices.size(); v++)
			{
				if (std::memcmp(&a[i].vertices[v], &b[i].vertices[v], sizeof(GSVertex)) != 0)
					return false;
			}
		}
		return true;
	}

	bool PrevEnvRegsEqual(const GSDrawingEnvironment& a, const GSDrawingEnvironment& b)
	{
		if (std::memcmp(&a.PRIM, &b.PRIM, sizeof(a.PRIM)) != 0)
			return false;
		if (std::memcmp(&a.PRMODE, &b.PRMODE, sizeof(a.PRMODE)) != 0)
			return false;
		if (std::memcmp(&a.PRMODECONT, &b.PRMODECONT, sizeof(a.PRMODECONT)) != 0)
			return false;
		if (std::memcmp(&a.TEXCLUT, &b.TEXCLUT, sizeof(a.TEXCLUT)) != 0)
			return false;
		if (std::memcmp(&a.SCANMSK, &b.SCANMSK, sizeof(a.SCANMSK)) != 0)
			return false;
		if (std::memcmp(&a.TEXA, &b.TEXA, sizeof(a.TEXA)) != 0)
			return false;
		if (std::memcmp(&a.FOGCOL, &b.FOGCOL, sizeof(a.FOGCOL)) != 0)
			return false;
		if (std::memcmp(&a.DIMX, &b.DIMX, sizeof(a.DIMX)) != 0)
			return false;
		if (std::memcmp(&a.DTHE, &b.DTHE, sizeof(a.DTHE)) != 0)
			return false;
		if (std::memcmp(&a.COLCLAMP, &b.COLCLAMP, sizeof(a.COLCLAMP)) != 0)
			return false;
		if (std::memcmp(&a.PABE, &b.PABE, sizeof(a.PABE)) != 0)
			return false;
		if (std::memcmp(&a.BITBLTBUF, &b.BITBLTBUF, sizeof(a.BITBLTBUF)) != 0)
			return false;
		if (std::memcmp(&a.TRXDIR, &b.TRXDIR, sizeof(a.TRXDIR)) != 0)
			return false;
		if (std::memcmp(&a.TRXPOS, &b.TRXPOS, sizeof(a.TRXPOS)) != 0)
			return false;
		if (std::memcmp(&a.TRXREG, &b.TRXREG, sizeof(a.TRXREG)) != 0)
			return false;
		for (int i = 0; i < 2; i++)
		{
			const GSDrawingContext& ca = a.CTXT[i];
			const GSDrawingContext& cb = b.CTXT[i];
			if (std::memcmp(&ca.XYOFFSET, &cb.XYOFFSET, sizeof(ca.XYOFFSET)) != 0)
				return false;
			if (std::memcmp(&ca.TEX0, &cb.TEX0, sizeof(ca.TEX0)) != 0)
				return false;
			if (std::memcmp(&ca.TEX1, &cb.TEX1, sizeof(ca.TEX1)) != 0)
				return false;
			if (std::memcmp(&ca.CLAMP, &cb.CLAMP, sizeof(ca.CLAMP)) != 0)
				return false;
			if (std::memcmp(&ca.MIPTBP1, &cb.MIPTBP1, sizeof(ca.MIPTBP1)) != 0)
				return false;
			if (std::memcmp(&ca.MIPTBP2, &cb.MIPTBP2, sizeof(ca.MIPTBP2)) != 0)
				return false;
			if (std::memcmp(&ca.SCISSOR, &cb.SCISSOR, sizeof(ca.SCISSOR)) != 0)
				return false;
			if (std::memcmp(&ca.ALPHA, &cb.ALPHA, sizeof(ca.ALPHA)) != 0)
				return false;
			if (std::memcmp(&ca.TEST, &cb.TEST, sizeof(ca.TEST)) != 0)
				return false;
			if (std::memcmp(&ca.FBA, &cb.FBA, sizeof(ca.FBA)) != 0)
				return false;
			if (std::memcmp(&ca.FRAME, &cb.FRAME, sizeof(ca.FRAME)) != 0)
				return false;
			if (std::memcmp(&ca.ZBUF, &cb.ZBUF, sizeof(ca.ZBUF)) != 0)
				return false;
			if (!ca.scissor.in.eq(cb.scissor.in) || !ca.scissor.cull.eq(cb.scissor.cull) || !ca.scissor.xyof.eq(cb.scissor.xyof))
				return false;
		}
		return true;
	}

	const char* KickSnapMismatch(const KickSnap& live, const KickSnap& ref)
	{
		if (live.head != ref.head)
			return "head";
		if (live.tail != ref.tail)
			return "tail";
		if (live.next != ref.next)
			return "next";
		if (live.xy_tail != ref.xy_tail)
			return "xy_tail";
		if (!live.xy[0].eq(ref.xy[0]))
			return "xy[0]";
		if (!live.xy[1].eq(ref.xy[1]))
			return "xy[1]";
		if (!live.xy[2].eq(ref.xy[2]))
			return "xy[2]";
		if (!live.xy[3].eq(ref.xy[3]))
			return "xy[3]";
		if (!live.xyhead.eq(ref.xyhead))
			return "xyhead";
		if (live.idx_tail != ref.idx_tail)
			return "idx_tail";
		if (std::memcmp(&live.v, &ref.v, sizeof(GSVertex)) != 0)
			return "v";
		if (live.q != ref.q)
			return "q";
		if (!live.temp_draw_rect.eq(ref.temp_draw_rect))
			return "temp_draw_rect";
		if (live.dirty_gs_regs != ref.dirty_gs_regs)
			return "dirty_gs_regs";
		if (live.backed_up_ctx != ref.backed_up_ctx)
			return "backed_up_ctx";
		if (live.texflush_flag != ref.texflush_flag)
			return "texflush_flag";
		if (!PrevEnvRegsEqual(live.prev_env, ref.prev_env))
			return "prev_env";
		return nullptr;
	}

	u32 CountFusedWouldTake(const std::vector<DrawRecord>& draws)
	{
		u32 n = 0;
		for (const DrawRecord& rec : draws)
		{
			if (rec.fused_would_take)
				n++;
		}
		return n;
	}

	u32 CountFusedMatchedScan(const std::vector<DrawRecord>& draws)
	{
		u32 n = 0;
		for (const DrawRecord& rec : draws)
		{
			if (rec.fused_matched_scan)
				n++;
		}
		return n;
	}

	bool TailsEqual(const BufferTail& a, const BufferTail& b)
	{
		if (a.vertex_head != b.vertex_head || a.vertex_tail != b.vertex_tail || a.vertex_next != b.vertex_next)
			return false;
		if (a.index_tail != b.index_tail)
			return false;
		if (a.leftover.size() != b.leftover.size())
			return false;
		for (size_t i = 0; i < a.leftover.size(); i++)
		{
			if (std::memcmp(&a.leftover[i], &b.leftover[i], sizeof(GSVertex)) != 0)
				return false;
		}
		return true;
	}

	struct KickCase
	{
		GSHWAutoFlushLevel level;
		u32 prim;
		const char* name;
	};

	void PrintTo(const KickCase& c, std::ostream* os)
	{
		*os << c.name;
	}

	class KickAutoFlushIntegration : public ::testing::TestWithParam<KickCase>
	{
	};

} // namespace

TEST_P(KickAutoFlushIntegration, PackedMatchesScalar)
{
	const KickCase c = GetParam();
	ConfigureGS(c.level);

	const std::vector<Vert> verts = MakeVertices(c.prim, 210);
	const std::vector<GIFPackedReg> setup = MakeSetupPacket(c.prim);
	const std::vector<GIFPackedReg> packed = MakePackedVertexPacket(c.prim, verts);
	const std::vector<GIFPackedReg> scalar = MakeScalarVertexPacket(c.prim, verts);

	RecordingRenderer path_c;
	TransferPacket(path_c, setup);
	TransferPacket(path_c, packed);
	const KickSnap end_kick_c = path_c.CaptureKick();
	const VertexTraceSnap end_vt_c = path_c.CaptureTrace();
	path_c.Flush(GSState::GSTRANSFER);
	const BufferTail tail_c = path_c.CaptureTail();

	RecordingRenderer path_s;
	TransferPacket(path_s, setup);
	TransferPacket(path_s, scalar);
	const KickSnap end_kick_s = path_s.CaptureKick();
	const VertexTraceSnap end_vt_s = path_s.CaptureTrace();
	path_s.Flush(GSState::GSTRANSFER);
	const BufferTail tail_s = path_s.CaptureTail();

	const u32 fused_c = CountFusedWouldTake(path_c.draws);
	const u32 fused_matches = CountFusedMatchedScan(path_c.draws);
	const char* fused_note = "fused";
	if (c.prim == GS_SPRITE || c.prim == GS_TRIANGLEFAN)
		fused_note = "scan only";
	std::fprintf(stderr, "KickAutoFlush %s C=%zu S=%zu fused_c=%u matches=%u %s\n",
		c.name, path_c.draws.size(), path_s.draws.size(), fused_c, fused_matches, fused_note);

	EXPECT_TRUE(DrawsEqual(path_c.draws, path_s.draws))
		<< "path C draws=" << path_c.draws.size() << " path S draws=" << path_s.draws.size()
		<< " level=" << static_cast<int>(c.level) << " prim=" << c.prim;
	for (size_t i = 0; i < path_c.draws.size(); i++)
	{
		EXPECT_TRUE(TracesEqual(path_c.draws[i].vt, path_c.draws[i].vt_scan))
			<< "path C fused vs scan at draw " << i << " case " << c.name;
		EXPECT_TRUE(path_c.draws[i].restore_ok)
			<< "path C restore Update != consumed at draw " << i << " case " << c.name;
	}
	for (size_t i = 0; i < path_s.draws.size(); i++)
	{
		EXPECT_TRUE(TracesEqual(path_s.draws[i].vt, path_s.draws[i].vt_scan))
			<< "path S fused vs scan at draw " << i << " case " << c.name;
		EXPECT_TRUE(path_s.draws[i].restore_ok)
			<< "path S restore Update != consumed at draw " << i << " case " << c.name;
	}
	if (path_c.draws.size() == path_s.draws.size())
	{
		for (size_t i = 0; i < path_c.draws.size(); i++)
		{
			EXPECT_TRUE(TracesEqual(path_c.draws[i].vt, path_s.draws[i].vt))
				<< "trace mismatch at draw " << i << " case " << c.name;
			const char* kick_field = KickSnapMismatch(path_c.draws[i].kick, path_s.draws[i].kick);
			EXPECT_EQ(kick_field, nullptr)
				<< "kick-field mismatch at draw " << i << " case " << c.name
				<< " field=" << (kick_field ? kick_field : "");
		}
	}
	EXPECT_TRUE(TracesEqual(end_vt_c, end_vt_s)) << "end-of-packet trace " << c.name;
	const char* end_field = KickSnapMismatch(end_kick_c, end_kick_s);
	EXPECT_EQ(end_field, nullptr)
		<< "end-of-packet kick " << c.name << " field=" << (end_field ? end_field : "");
	EXPECT_TRUE(TailsEqual(tail_c, tail_s));

	if (c.level == GSHWAutoFlushLevel::Disabled &&
		(c.prim == GS_TRIANGLESTRIP || c.prim == GS_TRIANGLELIST))
	{
		EXPECT_GT(fused_c, 0u)
			<< "Disabled strip/list path C never took fused bounds";
	}

	if (c.level == GSHWAutoFlushLevel::Enabled &&
		(c.prim == GS_TRIANGLESTRIP || c.prim == GS_TRIANGLELIST || c.prim == GS_TRIANGLEFAN))
	{
		EXPECT_GT(path_s.draws.size(), 1u)
			<< "Enabled triangle path S did not mid-packet flush";
	}
	if (c.level == GSHWAutoFlushLevel::SpritesOnly && c.prim == GS_SPRITE)
	{
		EXPECT_GT(path_s.draws.size(), 1u)
			<< "SpritesOnly sprite path S did not mid-packet flush";
	}
}

INSTANTIATE_TEST_SUITE_P(
	Cases, KickAutoFlushIntegration,
	::testing::Values(
		KickCase{GSHWAutoFlushLevel::Disabled, GS_TRIANGLESTRIP, "Disabled_Strip"},
		KickCase{GSHWAutoFlushLevel::Disabled, GS_TRIANGLELIST, "Disabled_List"},
		KickCase{GSHWAutoFlushLevel::Disabled, GS_SPRITE, "Disabled_Sprite"},
		KickCase{GSHWAutoFlushLevel::Disabled, GS_TRIANGLEFAN, "Disabled_Fan"},
		KickCase{GSHWAutoFlushLevel::SpritesOnly, GS_TRIANGLESTRIP, "SpritesOnly_Strip"},
		KickCase{GSHWAutoFlushLevel::SpritesOnly, GS_TRIANGLELIST, "SpritesOnly_List"},
		KickCase{GSHWAutoFlushLevel::SpritesOnly, GS_SPRITE, "SpritesOnly_Sprite"},
		KickCase{GSHWAutoFlushLevel::SpritesOnly, GS_TRIANGLEFAN, "SpritesOnly_Fan"},
		KickCase{GSHWAutoFlushLevel::Enabled, GS_TRIANGLESTRIP, "Enabled_Strip"},
		KickCase{GSHWAutoFlushLevel::Enabled, GS_TRIANGLELIST, "Enabled_List"},
		KickCase{GSHWAutoFlushLevel::Enabled, GS_SPRITE, "Enabled_Sprite"},
		KickCase{GSHWAutoFlushLevel::Enabled, GS_TRIANGLEFAN, "Enabled_Fan"}));
