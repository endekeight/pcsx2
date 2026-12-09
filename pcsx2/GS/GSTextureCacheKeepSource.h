// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"
#include <array>
#include <cstddef>

namespace GSTCKeepSource
{
	constexpr u32 kBlockCount = 0x4000;
	constexpr size_t kRangeCapacity = 8;
	struct BlockRange
	{
		u32 begin;
		u32 end;
	};
	struct DrawnRanges
	{
		std::array<BlockRange, kRangeCapacity> ranges{};
		size_t count = 0;
	};

	inline bool AnyValid(const u32* valid, u32 begin, u32 end)
	{
		if (!valid)
			return true;
		if (end <= begin)
			return false;
		const u32 length = end - begin >= kBlockCount ? kBlockCount : end - begin;
		for (u32 i = 0; i < length; i++)
		{
			const u32 block = (begin + i) % kBlockCount;
			if (valid[block >> 5] & (u32{1} << (block & 31)))
				return true;
		}
		return false;
	}

	inline bool AddAndMerge(DrawnRanges& drawn, u32 begin, u32 end)
	{
		if (end <= begin)
			return true;
		std::array<BlockRange, kRangeCapacity + 2> ranges{};
		size_t count = drawn.count;
		for (size_t i = 0; i < count; i++)
			ranges[i] = drawn.ranges[i];
		auto add = [&ranges, &count](u32 first, u32 last) {
			for (size_t i = 0; i < count;)
			{
				const BlockRange range = ranges[i];
				if (last < range.begin || first > range.end)
				{
					i++;
					continue;
				}
				first = first < range.begin ? first : range.begin;
				last = last > range.end ? last : range.end;
				ranges[i] = ranges[--count];
				i = 0;
			}
			ranges[count++] = {first, last};
		};
		const u32 length = end - begin;
		if (length >= kBlockCount)
		{
			count = 1;
			ranges[0] = {0, kBlockCount};
		}
		else
		{
			const u32 first = begin % kBlockCount;
			const u32 last = first + length;
			add(first, last < kBlockCount ? last : kBlockCount);
			if (last > kBlockCount)
				add(0, last - kBlockCount);
		}
		if (count > kRangeCapacity)
			return false;
		drawn = {};
		drawn.count = count;
		for (size_t i = 0; i < count; i++)
			drawn.ranges[i] = ranges[i];
		return true;
	}

	inline bool Intersects(const DrawnRanges& drawn, u32 begin, u32 end)
	{
		if (end <= begin)
			return false;
		const u32 length = end - begin;
		if (length >= kBlockCount)
			return drawn.count != 0;
		const u32 first = begin % kBlockCount;
		const u32 last = first + length;
		for (size_t i = 0; i < drawn.count; i++)
		{
			const BlockRange range = drawn.ranges[i];
			if ((first < range.end && last > range.begin) ||
				(last > kBlockCount && last - kBlockCount > range.begin))
				return true;
		}
		return false;
	}

	inline bool KeepOnDraw(bool enabled, const u32* valid, u32 start_bp, u32 end_bp)
	{
		return enabled && !AnyValid(valid, start_bp, end_bp);
	}
	inline u32 PageAlignedBegin(u32 block) { return block & ~0x1fu; }
	inline u32 PageAlignedEnd(u32 inclusive_end_block) { return (inclusive_end_block & ~0x1fu) + 0x20; }
	// Whole pages covered by an inclusive [start, end] block span; swizzled formats do not
	// keep block 0 in a page's top-left corner, so only page bounds are reliable.
	inline BlockRange PageRange(u32 start_block, u32 inclusive_end_block)
	{
		return {PageAlignedBegin(start_block), PageAlignedEnd(inclusive_end_block)};
	}
} // namespace GSTCKeepSource
