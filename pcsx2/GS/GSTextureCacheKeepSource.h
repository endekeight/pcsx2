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
		return !c.target && !c.repeating && !c.from_hash_cache && c.complete_layers == 0 && c.mipmap_levels == 1 &&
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
} // namespace GSTCKeepSource
