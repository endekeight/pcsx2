// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSTextureCacheFastLookup.h"
#include "GS/GSTextureCacheKeepSource.h"
#include "GS/GSLocalMemory.h"
#include <algorithm>
#include <gtest/gtest.h>

using namespace GSTCKeepSource;

TEST(TCIvmWalk, SurvivorSettledCases)
{
	// Format not shared -> settled regardless of other fields.
	EXPECT_TRUE(SurvivorSettled({false, false, true, true, true}));
	// Kept plain -> settled.
	EXPECT_TRUE(SurvivorSettled({true, true, false, false, false}));
	// Kept with from_hash_cache -> unsettled.
	EXPECT_FALSE(SurvivorSettled({true, true, true, false, false}));
	// Kept, repeating with partial invalidation disabled -> unsettled.
	EXPECT_FALSE(SurvivorSettled({true, true, false, true, true}));
	// Kept, repeating with partial invalidation enabled -> settled.
	EXPECT_TRUE(SurvivorSettled({true, true, false, false, true}));
	// Kept, not repeating with partial invalidation disabled -> settled.
	EXPECT_TRUE(SurvivorSettled({true, true, false, true, false}));
	// Not kept with shared format -> unsettled.
	EXPECT_FALSE(SurvivorSettled({true, false, false, false, false}));
}

TEST(TCIvmWalk, PageRangeInsideCases)
{
	// Equal ranges.
	EXPECT_TRUE(PageRangeInside(10, 5, 10, 5));
	// Inner strictly inside.
	EXPECT_TRUE(PageRangeInside(10, 5, 11, 3));
	// Inner starting before outer.
	EXPECT_FALSE(PageRangeInside(10, 5, 9, 3));
	// Inner ending one page past outer.
	EXPECT_FALSE(PageRangeInside(10, 5, 12, 4));
	// Outer wrapping past page 511 with inner on both sides of the wrap.
	EXPECT_TRUE(PageRangeInside(510, 4, 511, 2));
	EXPECT_TRUE(PageRangeInside(510, 4, 510, 4));
	// Inner wrapping past 511 while outer does not.
	EXPECT_FALSE(PageRangeInside(508, 4, 510, 3));
	// outer_first given as 512 + n.
	EXPECT_TRUE(PageRangeInside(512 + 10, 5, 11, 3));
	// outer_count 512 and 600 with any inner.
	EXPECT_TRUE(PageRangeInside(300, 512, 10, 50));
	EXPECT_TRUE(PageRangeInside(300, 600, 500, 200));
	// inner_count 0.
	EXPECT_TRUE(PageRangeInside(0, 0, 5, 0));
	EXPECT_TRUE(PageRangeInside(10, 5, 99, 0));
	// outer_count 0 with inner_count 1.
	EXPECT_FALSE(PageRangeInside(10, 0, 10, 1));
}

TEST(TCIvmWalk, StartBpAboveBpFallsOutsideFirstWalkRange)
{
	GSLocalMemory memory;
	const u32 bp = 0;
	const u32 bw = 2;
	const u32 psm = PSMCT32;
	const GSVector4i rect(64, 0, 128, 32);
	const GSOffset off(GSLocalMemory::m_psm[psm].info, bp, bw, psm);
	const u32 start_bp = GSLocalMemory::GetStartBlockAddress(bp, bw, psm, rect);
	const u32 end_bp = GSLocalMemory::GetUnwrappedEndBlockAddress(bp, bw, psm, rect);
	const int pages = (end_bp + ((1 << 5) - 1) - start_bp) >> 5;
	EXPECT_GT(start_bp, bp);
	EXPECT_EQ(pages, 1);

	u32 w2_first = 0, w2_count = 0;
	const GSVector2i page_size = GSLocalMemory::m_psm[psm].pgs;
	ASSERT_TRUE(FastLookupLoopPagesSpan(bp, bw, page_size.x, page_size.y, rect, w2_first, w2_count));
	EXPECT_EQ(w2_first, 1u);
	EXPECT_EQ(w2_count, 1u);
	EXPECT_FALSE(PageRangeInside(bp >> 5, static_cast<u32>(std::max(pages, 0)), w2_first, w2_count));
}
