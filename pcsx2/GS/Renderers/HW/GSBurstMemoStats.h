// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// C159: counts repeated bursts of CPU sprite copies. Ships 0.
#ifndef GS_BURST_MEMO_STATS
#define GS_BURST_MEMO_STATS 0
#endif

#include "GS/GSBlockId.h"
#include "GS/GSDrawingContext.h"
#include "GS/GSDrawingEnvironment.h"
#include "GS/GSLocalMemory.h"
#include "GS/GSRegs.h"
#include "GS/Renderers/Common/GSVertex.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace GSBurstMemoStats
{
	class RepeatCounter
	{
	public:
		static constexpr u32 HISTORY = 4;

		struct Counters
		{
			u64 copies = 0;
			u64 clut_copies = 0;
			u64 mip_copies = 0;
			u64 failed = 0;
			u64 sw_ns = 0;
			u64 hash_ns = 0;
			u64 bursts = 0;
			u64 repeat_bursts = 0;
			u64 repeat_ns = 0;
			u64 strict_bursts = 0;
			u64 strict_ns = 0;
			u64 prefix_copies = 0;
			u64 prefix_ns = 0;
			u64 loose_bursts = 0;
			u64 loose_ns = 0;
			u64 any_copies = 0;
			u64 any_ns = 0;
			u64 geom_copies = 0;
			u64 geom_ns = 0;
			u64 out_bursts = 0;
			u64 out_ns = 0;
			u64 out_any_copies = 0;
			u64 out_any_ns = 0;
			u64 unsure_copies = 0;
			u64 unsure_ns = 0;
			u64 ord_bursts[8] = {};
			u64 ord_ns[8] = {};
			u64 ord_loose_ns[8] = {};
			u64 ord_any_ns[8] = {};
			u64 ord_out_ns[8] = {};
			u64 ord_out_any_ns[8] = {};
		};

		void AddCopy(u64 packet, u64 read, u64 pre, u64 sw_ns, bool hashed, u64 loose_packet = 0, u64 loose_read = 0, u64 out_hash = 0, bool out_unsure = false)
		{
			if (!m_burst_open)
			{
				m_burst_open = true;
				m_burst_all_hashed = true;
				m_prefix_active = true;
				m_chain = GSBlockId::kCombineInit;
				m_strict_chain = GSBlockId::kCombineInit;
				m_loose_chain = GSBlockId::kCombineInit;
				m_burst_sw_ns = 0;
				m_burst_any_ns = 0;
				m_burst_out_any_ns = 0;
				m_burst_prefixes.clear();
				m_burst_out.clear();
			}

			m_counters.copies++;
			m_counters.sw_ns += sw_ns;
			m_burst_sw_ns += sw_ns;
			m_frame_had_copy = true;

			if (!hashed)
			{
				m_burst_all_hashed = false;
				m_prefix_active = false;
				m_burst_prefixes.clear();
				return;
			}

			m_chain = GSBlockId::Combine(GSBlockId::Combine(m_chain, packet), read);
			m_strict_chain = GSBlockId::Combine(GSBlockId::Combine(GSBlockId::Combine(m_strict_chain, packet), read), pre);
			m_loose_chain = GSBlockId::Combine(GSBlockId::Combine(m_loose_chain, loose_packet), loose_read);

			if (m_prefix_active)
			{
				const auto it = m_prefix_history.find(m_chain);
				if (it != m_prefix_history.end() && (m_frame - it->second) <= HISTORY)
				{
					m_counters.prefix_copies++;
					m_counters.prefix_ns += sw_ns;
				}
				else
				{
					m_prefix_active = false;
				}
			}

			if (m_burst_all_hashed)
				m_burst_prefixes.push_back(m_chain);

			const u64 any_key = GSBlockId::Combine(loose_packet, loose_read);
			const auto any_it = m_any_history.find(any_key);
			if (any_it != m_any_history.end() && (m_frame - any_it->second) <= HISTORY)
			{
				m_counters.any_copies++;
				m_counters.any_ns += sw_ns;
				m_burst_any_ns += sw_ns;
			}
			m_any_history[any_key] = m_frame;

			const auto geom_it = m_geom_history.find(loose_packet);
			if (geom_it != m_geom_history.end() && (m_frame - geom_it->second) <= HISTORY)
			{
				m_counters.geom_copies++;
				m_counters.geom_ns += sw_ns;
			}
			m_geom_history[loose_packet] = m_frame;

			if (out_unsure)
			{
				m_counters.unsure_copies++;
				m_counters.unsure_ns += sw_ns;
			}

			bool out_any_hit = out_unsure || (m_has_last_unsure && (m_frame - m_last_unsure_frame) <= HISTORY);
			if (!out_any_hit)
			{
				const auto out_any_it = m_out_any_history.find(out_hash);
				if (out_any_it != m_out_any_history.end() && (m_frame - out_any_it->second) <= HISTORY)
					out_any_hit = true;
			}
			if (out_any_hit)
			{
				m_counters.out_any_copies++;
				m_counters.out_any_ns += sw_ns;
				m_burst_out_any_ns += sw_ns;
			}
			if (out_unsure)
			{
				m_has_last_unsure = true;
				m_last_unsure_frame = m_frame;
			}
			else
			{
				m_out_any_history[out_hash] = m_frame;
			}

			m_burst_out.push_back({out_hash, out_unsure});
		}

		void EndBurst()
		{
			if (!m_burst_open)
				return;

			m_burst_open = false;
			m_counters.bursts++;

			const u32 ord_slot = (m_burst_ord < 7) ? m_burst_ord : 7;
			m_burst_ord++;
			m_counters.ord_bursts[ord_slot]++;
			m_counters.ord_ns[ord_slot] += m_burst_sw_ns;
			m_counters.ord_any_ns[ord_slot] += m_burst_any_ns;
			m_counters.ord_out_any_ns[ord_slot] += m_burst_out_any_ns;

			if (m_burst_all_hashed)
			{
				const auto final_it = m_final_history.find(m_chain);
				if (final_it != m_final_history.end() && (m_frame - final_it->second) <= HISTORY)
				{
					m_counters.repeat_bursts++;
					m_counters.repeat_ns += m_burst_sw_ns;
				}

				const auto strict_it = m_strict_history.find(m_strict_chain);
				if (strict_it != m_strict_history.end() && (m_frame - strict_it->second) <= HISTORY)
				{
					m_counters.strict_bursts++;
					m_counters.strict_ns += m_burst_sw_ns;
				}

				const auto loose_it = m_loose_history.find(m_loose_chain);
				if (loose_it != m_loose_history.end() && (m_frame - loose_it->second) <= HISTORY)
				{
					m_counters.loose_bursts++;
					m_counters.loose_ns += m_burst_sw_ns;
					m_counters.ord_loose_ns[ord_slot] += m_burst_sw_ns;
				}

				auto& bucket = m_out_burst_history[m_burst_out.size()];
				for (const auto& eb : bucket)
				{
					if ((m_frame - eb.frame) > HISTORY)
						continue;
					bool match = true;
					for (size_t k = 0; k < m_burst_out.size(); k++)
					{
						if (!m_burst_out[k].unsure && !eb.copies[k].unsure && m_burst_out[k].hash != eb.copies[k].hash)
						{
							match = false;
							break;
						}
					}
					if (match)
					{
						m_counters.out_bursts++;
						m_counters.out_ns += m_burst_sw_ns;
						m_counters.ord_out_ns[ord_slot] += m_burst_sw_ns;
						break;
					}
				}
				bucket.push_back({m_frame, m_burst_out});

				for (u64 prefix : m_burst_prefixes)
					m_prefix_history[prefix] = m_frame;
				m_final_history[m_chain] = m_frame;
				m_strict_history[m_strict_chain] = m_frame;
				m_loose_history[m_loose_chain] = m_frame;
			}

			m_burst_prefixes.clear();
			m_burst_out.clear();
		}

		void EndFrame(bool idle)
		{
			EndBurst();

			if (m_frame_had_copy)
			{
				m_burst_ord = 0;
				if (!idle)
				{
					m_frame++;
					PruneMap(m_prefix_history);
					PruneMap(m_final_history);
					PruneMap(m_strict_history);
					PruneMap(m_loose_history);
					PruneMap(m_any_history);
					PruneMap(m_geom_history);
					PruneMap(m_out_any_history);
					for (auto it = m_out_burst_history.begin(); it != m_out_burst_history.end();)
					{
						auto& vec = it->second;
						vec.erase(
							std::remove_if(vec.begin(), vec.end(), [this](const OutBurstEntry& e) {
								return (m_frame - e.frame) > HISTORY;
							}),
							vec.end());
						if (vec.empty())
							it = m_out_burst_history.erase(it);
						else
							++it;
					}
				}
			}

			m_frame_had_copy = false;
		}

		Counters& GetCounters() { return m_counters; }

		void ResetCounters() { m_counters = {}; }

		u32 CurrentSlot() const { return (m_burst_ord < 7) ? m_burst_ord : 7; }

		u64 Frame() const { return m_frame; }

	private:
		void PruneMap(std::unordered_map<u64, u64>& map)
		{
			for (auto it = map.begin(); it != map.end();)
			{
				if ((m_frame - it->second) > HISTORY)
					it = map.erase(it);
				else
					++it;
			}
		}

		struct OutEntry
		{
			u64 hash;
			bool unsure;
		};

		struct OutBurstEntry
		{
			u64 frame;
			std::vector<OutEntry> copies;
		};

		Counters m_counters;
		u64 m_frame = 0;
		bool m_frame_had_copy = false;
		bool m_burst_open = false;
		bool m_burst_all_hashed = true;
		bool m_prefix_active = true;
		bool m_has_last_unsure = false;
		u32 m_burst_ord = 0;
		u64 m_chain = GSBlockId::kCombineInit;
		u64 m_strict_chain = GSBlockId::kCombineInit;
		u64 m_loose_chain = GSBlockId::kCombineInit;
		u64 m_burst_sw_ns = 0;
		u64 m_burst_any_ns = 0;
		u64 m_burst_out_any_ns = 0;
		u64 m_last_unsure_frame = 0;
		std::vector<u64> m_burst_prefixes;
		std::vector<OutEntry> m_burst_out;
		std::unordered_map<u64, u64> m_prefix_history;
		std::unordered_map<u64, u64> m_final_history;
		std::unordered_map<u64, u64> m_strict_history;
		std::unordered_map<u64, u64> m_loose_history;
		std::unordered_map<u64, u64> m_any_history;
		std::unordered_map<u64, u64> m_geom_history;
		std::unordered_map<u64, u64> m_out_any_history;
		std::unordered_map<size_t, std::vector<OutBurstEntry>> m_out_burst_history;
	};

	inline u64 PacketHash(const GSDrawingContext& ctx, const GSDrawingEnvironment& env, const GSVertex* v, u32 nverts, const u16* idx, u32 nindex)
	{
		const bool tme = env.PRIM.TME != 0;
		const bool fge = env.PRIM.FGE != 0;
		const bool abe = env.PRIM.ABE != 0;
		const bool fst = env.PRIM.FST != 0;
		const bool zte = ctx.TEST.ZTE != 0;
		const bool dthe = env.DTHE.DTHE != 0;
		const GSLocalMemory::psm_t& tex_psm = GSLocalMemory::m_psm[ctx.TEX0.PSM];
		const bool has_pal = tme && tex_psm.pal > 0;
		const bool use_texa = tme && (tex_psm.bpp == 16 || tex_psm.trbpp == 24 || (has_pal && GSLocalMemory::m_psm[ctx.TEX0.CPSM].bpp == 16));

		constexpr u64 kPrimCtxtBit = u64{1} << 9;
		constexpr u64 kTex0Low37Mask = (u64{1} << 37) - 1;

		const u64 regs[21] = {
			ctx.XYOFFSET.U64,
			ctx.SCISSOR.U64,
			ctx.TEST.U64,
			ctx.FBA.U64,
			ctx.FRAME.U64,
			env.SCANMSK.U64,
			env.DTHE.U64,
			env.COLCLAMP.U64,
			env.PRIM.U64 & ~kPrimCtxtBit,
			tme ? (has_pal ? ctx.TEX0.U64 : (ctx.TEX0.U64 & kTex0Low37Mask)) : 0,
			tme ? ctx.TEX1.U64 : 0,
			tme ? ctx.CLAMP.U64 : 0,
			tme ? ctx.MIPTBP1.U64 : 0,
			tme ? ctx.MIPTBP2.U64 : 0,
			abe ? ctx.ALPHA.U64 : 0,
			abe ? env.PABE.U64 : 0,
			zte ? ctx.ZBUF.U64 : 0,
			(has_pal && ctx.TEX0.CSM) ? env.TEXCLUT.U64 : 0,
			use_texa ? env.TEXA.U64 : 0,
			fge ? env.FOGCOL.U64 : 0,
			dthe ? env.DIMX.U64 : 0,
		};

		GSBlockId::Stream stream;
		stream.Reset();
		stream.Add(reinterpret_cast<const u8*>(regs), sizeof(regs));

		const bool use_stq = tme && !fst;
		const bool use_uv = tme && fst;

		for (u32 i = 0; i < nverts; i++)
		{
			u32 words[8] = {};
			if (use_stq)
			{
				std::memcpy(&words[0], &v[i].ST, sizeof(GIFRegST));
				words[3] = v[i].RGBAQ.U32[1];
			}
			words[2] = v[i].RGBAQ.U32[0];
			words[4] = v[i].XYZ.U32[0];
			if (zte)
				words[5] = v[i].XYZ.Z;
			if (use_uv)
				words[6] = v[i].UV;
			if (fge)
				words[7] = v[i].FOG;
			stream.Add(reinterpret_cast<const u8*>(words), sizeof(words));
		}

		if (nindex > 0)
			stream.Add(reinterpret_cast<const u8*>(idx), static_cast<size_t>(nindex) * sizeof(u16));

		const u32 counts[2] = {nverts, nindex};
		stream.Add(reinterpret_cast<const u8*>(counts), sizeof(counts));
		return stream.Finish();
	}

	inline u32 OutputKeepMask(u32 psm, u32 fbmsk)
	{
		const GSLocalMemory::psm_t& info = GSLocalMemory::m_psm[psm];
		const u32 writable = ~fbmsk;
		if (info.fmt == GSLocalMemory::PSM_FMT_24)
			return writable & 0x00ffffffu;
		if (info.fmt == GSLocalMemory::PSM_FMT_16)
		{
			u32 mask = writable & 0x00f8f8f8u;
			if ((writable & 0x80000000u) != 0)
				mask |= 0xff000000u;
			return mask;
		}
		return writable & info.fmsk;
	}

	inline u64 OutputHash(const GSVector4i& box, const GSVector4i* rects, size_t nrects, const u32* pixels, int pitch_pixels, u32 keep_mask)
	{
		const int w = std::max(0, box.width());
		const int h = std::max(0, box.height());

		GSBlockId::Stream stream;
		stream.Reset();
		const u32 dims[2] = {static_cast<u32>(w), static_cast<u32>(h)};
		stream.Add(reinterpret_cast<const u8*>(dims), sizeof(dims));

		if (w == 0 || h == 0)
			return stream.Finish();

		std::vector<u8> cov(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
		for (size_t i = 0; i < nrects; i++)
		{
			const int rx0 = std::max(0, rects[i].left - box.left);
			const int rx1 = std::min(w, rects[i].right - box.left);
			const int ry0 = std::max(0, rects[i].top - box.top);
			const int ry1 = std::min(h, rects[i].bottom - box.top);
			if (rx0 < rx1 && ry0 < ry1)
			{
				const size_t span = static_cast<size_t>(rx1 - rx0);
				for (int y = ry0; y < ry1; y++)
					std::memset(&cov[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(rx0)], 1, span);
			}
		}

		stream.Add(cov.data(), cov.size());

		for (int y = 0; y < h; y++)
		{
			const u8* cov_row = &cov[static_cast<size_t>(y) * static_cast<size_t>(w)];
			const u32* px_row = pixels + static_cast<size_t>(y) * static_cast<size_t>(pitch_pixels);
			for (int x = 0; x < w; x++)
			{
				if (cov_row[x])
				{
					const u32 val = px_row[x] & keep_mask;
					stream.Add(reinterpret_cast<const u8*>(&val), sizeof(val));
				}
			}
		}

		return stream.Finish();
	}

	inline u64 LoosePacketHash(const GSDrawingContext& ctx, const GSDrawingEnvironment& env, const GSVertex* v, const u16* idx, u32 nindex, const GSVector4i& box, bool sprite, bool linear, bool mipmap)
	{
		const bool ate = ctx.TEST.ATE != 0;
		const bool date = ctx.TEST.DATE != 0;
		const bool zte = (ctx.TEST.ZTE != 0) && !(ctx.TEST.ZTST == ZTST_ALWAYS && ctx.ZBUF.ZMSK != 0);
		const bool dthe = env.DTHE.DTHE != 0;
		const bool tme = env.PRIM.TME != 0;
		const bool fge = env.PRIM.FGE != 0;
		const bool abe = env.PRIM.ABE != 0;
		const bool fst = tme && (env.PRIM.FST != 0);
		const u64 dimx = dthe ? (env.DIMX.U64 & 0x7777777777777777ULL) : 0;

		u32 hdr[47] = {};
		hdr[0] = static_cast<u32>(box.x);
		hdr[1] = static_cast<u32>(box.y);
		hdr[2] = static_cast<u32>(box.z);
		hdr[3] = static_cast<u32>(box.w);

		hdr[4] = ctx.FRAME.FBP;
		hdr[5] = ctx.FRAME.FBW;
		hdr[6] = ctx.FRAME.PSM;
		hdr[7] = ctx.FRAME.FBMSK & GSLocalMemory::m_psm[ctx.FRAME.PSM].fmsk;

		hdr[8] = ate ? 1u : 0u;
		if (ate)
		{
			hdr[9] = ctx.TEST.ATST;
			hdr[10] = ctx.TEST.AREF;
			hdr[11] = ctx.TEST.AFAIL;
		}
		hdr[12] = date ? 1u : 0u;
		if (date)
			hdr[13] = ctx.TEST.DATM;
		hdr[14] = zte ? 1u : 0u;
		if (zte)
			hdr[15] = ctx.TEST.ZTST;

		hdr[16] = ctx.FBA.FBA;
		hdr[17] = env.SCANMSK.MSK;
		hdr[18] = env.COLCLAMP.CLAMP;
		hdr[19] = dthe ? 1u : 0u;
		hdr[20] = static_cast<u32>(dimx);
		hdr[21] = static_cast<u32>(dimx >> 32);

		hdr[22] = env.PRIM.PRIM;
		hdr[23] = tme ? 1u : 0u;
		hdr[24] = fge ? 1u : 0u;
		hdr[25] = abe ? 1u : 0u;
		hdr[26] = env.PRIM.AA1;
		hdr[27] = fst ? 1u : 0u;
		hdr[28] = !sprite ? env.PRIM.IIP : 0u;

		if (tme)
		{
			hdr[29] = ctx.TEX0.TW;
			hdr[30] = ctx.TEX0.TH;
			hdr[31] = ctx.TEX0.TCC;
			hdr[32] = ctx.TEX0.TFX;
			hdr[33] = linear ? 1u : 0u;
			hdr[34] = ctx.CLAMP.WMS;
			hdr[35] = ctx.CLAMP.WMT;
			if (ctx.CLAMP.WMS >= 2)
			{
				hdr[36] = ctx.CLAMP.MINU;
				hdr[37] = ctx.CLAMP.MAXU;
			}
			if (ctx.CLAMP.WMT >= 2)
			{
				hdr[38] = static_cast<u32>(ctx.CLAMP.MINV);
				hdr[39] = ctx.CLAMP.MAXV;
			}
			hdr[40] = mipmap ? 1u : 0u;
		}

		if (abe)
		{
			hdr[41] = ctx.ALPHA.A;
			hdr[42] = ctx.ALPHA.B;
			hdr[43] = ctx.ALPHA.C;
			hdr[44] = ctx.ALPHA.D;
			if (ctx.ALPHA.C == 2)
				hdr[45] = ctx.ALPHA.FIX;
			hdr[46] = env.PABE.PABE;
		}

		GSBlockId::Stream stream;
		stream.Reset();
		stream.Add(reinterpret_cast<const u8*>(hdr), sizeof(hdr));

		if (tme && mipmap)
		{
			u32 mip[18] = {};
			mip[0] = ctx.TEX1.LCM;
			mip[1] = ctx.TEX1.MXL;
			mip[2] = ctx.TEX1.MMAG;
			mip[3] = ctx.TEX1.MMIN;
			mip[4] = ctx.TEX1.L;
			mip[5] = static_cast<u32>(ctx.TEX1.K);
			mip[6] = static_cast<u32>(ctx.MIPTBP1.TBP1);
			mip[7] = static_cast<u32>(ctx.MIPTBP1.TBW1);
			mip[8] = static_cast<u32>(ctx.MIPTBP1.TBP2);
			mip[9] = static_cast<u32>(ctx.MIPTBP1.TBW2);
			mip[10] = static_cast<u32>(ctx.MIPTBP1.TBP3);
			mip[11] = static_cast<u32>(ctx.MIPTBP1.TBW3);
			mip[12] = static_cast<u32>(ctx.MIPTBP2.TBP4);
			mip[13] = static_cast<u32>(ctx.MIPTBP2.TBW4);
			mip[14] = static_cast<u32>(ctx.MIPTBP2.TBP5);
			mip[15] = static_cast<u32>(ctx.MIPTBP2.TBW5);
			mip[16] = static_cast<u32>(ctx.MIPTBP2.TBP6);
			mip[17] = static_cast<u32>(ctx.MIPTBP2.TBW6);
			stream.Add(reinterpret_cast<const u8*>(mip), sizeof(mip));
		}

		if (fge)
		{
			const u32 fogcol = env.FOGCOL.U32[0] & 0xffffffu;
			stream.Add(reinterpret_cast<const u8*>(&fogcol), sizeof(fogcol));
		}

		if (zte)
		{
			const u32 zbuf[3] = {ctx.ZBUF.ZBP, ctx.ZBUF.PSM, ctx.ZBUF.ZMSK};
			stream.Add(reinterpret_cast<const u8*>(zbuf), sizeof(zbuf));
		}

		stream.Add(reinterpret_cast<const u8*>(&nindex), sizeof(nindex));

		const u32 ofx = ctx.XYOFFSET.OFX & 0xffffu;
		const u32 ofy = ctx.XYOFFSET.OFY & 0xffffu;
		const u32 z_mask = zte ? (0xffffffffu >> (GSLocalMemory::m_psm[ctx.ZBUF.PSM].fmt * 8)) : 0u;
		const bool decal = tme && (ctx.TEX0.TFX == TFX_DECAL);
		const bool tcc = ctx.TEX0.TCC != 0;

		for (u32 i = 0; i < nindex; i++)
		{
			const GSVertex& vtx = v[idx[i]];
			u32 words[8] = {};
			words[0] = static_cast<u32>(static_cast<s32>(vtx.XYZ.X) - static_cast<s32>(ofx));
			words[1] = static_cast<u32>(static_cast<s32>(vtx.XYZ.Y) - static_cast<s32>(ofy));

			if (tme)
			{
				if (fst)
					words[2] = vtx.UV & 0x3fff3fffu;
				else
					std::memcpy(&words[2], &vtx.ST, sizeof(GIFRegST));
			}

			if (!(sprite && (i & 1u) == 0))
			{
				if (tme && !fst)
					words[4] = vtx.RGBAQ.U32[1];

				if (decal)
					words[5] = tcc ? 0u : static_cast<u32>(vtx.RGBAQ.A);
				else
					words[5] = vtx.RGBAQ.U32[0];

				if (zte)
					words[6] = vtx.XYZ.Z & z_mask;

				if (fge)
					words[7] = vtx.FOG;
			}

			stream.Add(reinterpret_cast<const u8*>(words), sizeof(words));
		}

		return stream.Finish();
	}
} // namespace GSBurstMemoStats
