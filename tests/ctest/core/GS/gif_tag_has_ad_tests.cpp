// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GifTagHasAD.h"

#include <gtest/gtest.h>

#include <random>

namespace
{

	u64 MaskRegs(u64 raw, u32 nRegs)
	{
		return raw & (~0ULL >> (64 - nRegs * 4));
	}

	bool ReferenceHasAD(u64 masked_regs, u32 nRegs)
	{
		for (u32 i = 0; i < nRegs; i++)
		{
			if (((masked_regs >> (i * 4)) & 0xf) == GIF_REG_A_D)
				return true;
		}
		return false;
	}

} // namespace

TEST(GifTagHasAD, SingleNibbleInRange)
{
	for (u32 nRegs = 1; nRegs <= 16; nRegs++)
	{
		for (u32 pos = 0; pos < nRegs; pos++)
		{
			const u64 raw = 0xEULL << (pos * 4);
			const u64 masked = MaskRegs(raw, nRegs);
			EXPECT_TRUE(GifTagHasAD(masked)) << "nRegs=" << nRegs << " pos=" << pos;
			EXPECT_EQ(GifTagHasAD(masked), ReferenceHasAD(masked, nRegs));
		}
	}
}

TEST(GifTagHasAD, OnlyPastNRegsIsFalse)
{
	for (u32 nRegs = 1; nRegs <= 15; nRegs++)
	{
		for (u32 pos = nRegs; pos < 16; pos++)
		{
			const u64 raw = 0xEULL << (pos * 4);
			const u64 masked = MaskRegs(raw, nRegs);
			EXPECT_FALSE(GifTagHasAD(masked)) << "nRegs=" << nRegs << " pos=" << pos;
			EXPECT_EQ(GifTagHasAD(masked), ReferenceHasAD(masked, nRegs));
		}
	}
}

TEST(GifTagHasAD, AdjacentFAndDAnd0)
{
	const u64 patterns[] = {
		0xFD0ULL,
		0x0DEULL,
		0xE0FULL,
		0xDEFULL,
		0xF0DULL,
		0x0FDULL,
	};
	for (u32 nRegs = 1; nRegs <= 16; nRegs++)
	{
		for (u64 pattern : patterns)
		{
			for (u32 shift = 0; shift + 3 <= 16; shift++)
			{
				const u64 raw = pattern << (shift * 4);
				const u64 masked = MaskRegs(raw, nRegs);
				EXPECT_EQ(GifTagHasAD(masked), ReferenceHasAD(masked, nRegs))
					<< "nRegs=" << nRegs << " pattern=0x" << std::hex << pattern << " shift=" << std::dec << shift;
			}
		}
	}
}

TEST(GifTagHasAD, RandomMillion)
{
	std::mt19937_64 rng(0xC141C141C141C141ULL);
	for (int i = 0; i < 1000000; i++)
	{
		const u32 nRegs = static_cast<u32>((rng() % 16) + 1);
		const u64 raw = rng();
		const u64 masked = MaskRegs(raw, nRegs);
		EXPECT_EQ(GifTagHasAD(masked), ReferenceHasAD(masked, nRegs)) << "i=" << i << " nRegs=" << nRegs;
	}
}
