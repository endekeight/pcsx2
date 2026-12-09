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
} // namespace GSTCKeepSource
