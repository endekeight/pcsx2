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
		};

		void AddCopy(u64 packet, u64 read, u64 pre, u64 sw_ns, bool hashed)
		{
			if (!m_burst_open)
			{
				m_burst_open = true;
				m_burst_all_hashed = true;
				m_prefix_active = true;
				m_chain = GSBlockId::kCombineInit;
				m_strict_chain = GSBlockId::kCombineInit;
				m_burst_sw_ns = 0;
				m_burst_prefixes.clear();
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
		}

		void EndBurst()
		{
			if (!m_burst_open)
				return;

			m_burst_open = false;
			m_counters.bursts++;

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

				for (u64 prefix : m_burst_prefixes)
					m_prefix_history[prefix] = m_frame;
				m_final_history[m_chain] = m_frame;
				m_strict_history[m_strict_chain] = m_frame;
			}

			m_burst_prefixes.clear();
		}

		void EndFrame(bool idle)
		{
			EndBurst();

			if (m_frame_had_copy && !idle)
			{
				m_frame++;
				PruneMap(m_prefix_history);
				PruneMap(m_final_history);
				PruneMap(m_strict_history);
			}

			m_frame_had_copy = false;
		}

		Counters& GetCounters() { return m_counters; }

		void ResetCounters() { m_counters = {}; }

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

		Counters m_counters;
		u64 m_frame = 0;
		bool m_frame_had_copy = false;
		bool m_burst_open = false;
		bool m_burst_all_hashed = true;
		bool m_prefix_active = true;
		u64 m_chain = GSBlockId::kCombineInit;
		u64 m_strict_chain = GSBlockId::kCombineInit;
		u64 m_burst_sw_ns = 0;
		std::vector<u64> m_burst_prefixes;
		std::unordered_map<u64, u64> m_prefix_history;
		std::unordered_map<u64, u64> m_final_history;
		std::unordered_map<u64, u64> m_strict_history;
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
} // namespace GSBurstMemoStats
