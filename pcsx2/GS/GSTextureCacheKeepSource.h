// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"
#include <array>

namespace GSTCKeepSource
{
	constexpr u32 kPageCount = 512;
	struct PageBits
	{
		std::array<u32, kPageCount / 32> words{};
		bool any = false;

		void Set(u32 page)
		{
			page %= kPageCount;
			words[page / 32] |= u32{1} << (page % 32);
			any = true;
		}
		bool Test(u32 page) const
		{
			page %= kPageCount;
			return (words[page / 32] & (u32{1} << (page % 32))) != 0;
		}
		void Clear()
		{
			words.fill(0);
			any = false;
		}
	};

	inline bool PageUploaded(const u32* valid, u32 page)
	{
		return !valid || valid[page % kPageCount] != 0;
	}

	struct KeepCandidate
	{
		bool target;
		bool repeating;
		bool from_hash_cache;
		u32 complete_layers;
		u32 mipmap_levels;
		u32 source_tbw;
		u32 draw_bw;
	};

	inline bool KeepCandidateAllowed(const KeepCandidate& c)
	{
		return !c.target && !c.from_hash_cache && c.complete_layers == 0 && c.mipmap_levels == 1 &&
		       c.source_tbw != 0 && c.draw_bw != 0;
	}

	template <typename LoopPagesWithBreak>
	inline bool AnyPageUploaded(const u32* valid, const LoopPagesWithBreak& loop)
	{
		bool hit = false;
		loop([&](u32 page) {
			hit = PageUploaded(valid, page);
			return !hit;
		});
		return hit;
	}

	template <typename LoopPagesWithBreak>
	inline bool AnyPageDrawn(const PageBits& drawn, const LoopPagesWithBreak& loop)
	{
		if (!drawn.any)
			return false;
		bool hit = false;
		loop([&](u32 page) {
			hit = drawn.Test(page);
			return !hit;
		});
		return hit;
	}

	// Read-side rule: a kept source is removed before a lookup returns it when the read may touch a drawn page.
	template <typename LoopPagesWithBreak>
	inline bool RemoveOnRead(const PageBits& drawn, u32 read_bw, bool read_rect_empty, const LoopPagesWithBreak& loop)
	{
		if (!drawn.any)
			return false;
		if (read_bw == 0)
			return true;
		return !read_rect_empty && AnyPageDrawn(drawn, loop);
	}

	template <typename LoopPages>
	inline void RecordPages(PageBits& drawn, const LoopPages& loop)
	{
		loop([&](u32 page) { drawn.Set(page); });
	}

	inline bool RemoveOnDraw(bool keep_enabled, bool eligible)
	{
		return !keep_enabled || !eligible;
	}

	// A source that survives the first walk after a draw is settled when the second walk cannot change it:
	// its format shares no bits with the draw, or the keep rule kept it and the second walk would not remove it.
	struct SurvivorState
	{
		bool shares_format;
		bool kept;
		bool from_hash_cache;
		bool partial_invalidation_disabled; // UserHacks_DisablePartialInvalidation
		bool repeating;
	};

	inline bool SurvivorSettled(const SurvivorState& s)
	{
		return !s.shares_format || (s.kept && !s.from_hash_cache && !(s.partial_invalidation_disabled && s.repeating));
	}

	// True when every page of [inner_first, inner_first + inner_count) lies in the outer range, modulo kPageCount.
	inline bool PageRangeInside(u32 outer_first, u32 outer_count, u32 inner_first, u32 inner_count)
	{
		if (inner_count == 0)
			return true;
		if (outer_count >= kPageCount)
			return true;
		const u32 offset = (inner_first - outer_first) % kPageCount;
		return offset < outer_count && inner_count <= outer_count - offset;
	}

	inline bool SharesBits(const u32* shared_bits, u32 psm)
	{
		return (shared_bits[psm >> 5] & (1u << (psm & 0x1f))) == 0;
	}

	struct DrawSourceOverlap
	{
		const u32* shared_bits;
		u32 source_psm;
		bool target;
		u32 draw_bp;
		u32 start_bp;
		u32 end_bp;
		u32 from_target_bp;
		u32 source_bp;
	};

	template <typename GetSourceEndBlock>
	inline bool DrawHitsSource(const DrawSourceOverlap& d, GetSourceEndBlock&& get_source_end_bp)
	{
		if (!SharesBits(d.shared_bits, d.source_psm))
			return false;
		if (d.target)
			return d.from_target_bp == d.draw_bp;
		return d.end_bp > d.source_bp && d.start_bp < get_source_end_bp();
	}
} // namespace GSTCKeepSource
