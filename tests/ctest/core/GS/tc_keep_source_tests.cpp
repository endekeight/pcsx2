// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSTextureCacheKeepSource.h"
#include <gtest/gtest.h>

using namespace GSTCKeepSource;

TEST(TCKeepSource, NoValidBlockKeepsAndRecords)
{
	u32 valid[kBlockCount / 32] = {};
	DrawnRanges ranges;
	EXPECT_TRUE(KeepOnDraw(true, valid, 100, 200));
	ASSERT_TRUE(AddAndMerge(ranges, 100, 200));
	EXPECT_EQ(ranges.count, 1u);
}
TEST(TCKeepSource, AnyValidBlockRemoves)
{
	u32 valid[kBlockCount / 32] = {};
	valid[3] = 1u << 4;
	EXPECT_FALSE(KeepOnDraw(true, valid, 100, 101));
}
TEST(TCKeepSource, NullBitmapRemoves)
{
	EXPECT_FALSE(KeepOnDraw(true, nullptr, 100, 200));
}
TEST(TCKeepSource, ReadInsideRecordedRangeRemoves)
{
	DrawnRanges ranges;
	ASSERT_TRUE(AddAndMerge(ranges, 100, 200));
	EXPECT_TRUE(Intersects(ranges, 150, 151));
}
TEST(TCKeepSource, ReadOutsideRecordedRangeKeeps)
{
	DrawnRanges ranges;
	ASSERT_TRUE(AddAndMerge(ranges, 100, 200));
	EXPECT_FALSE(Intersects(ranges, 200, 201));
}
TEST(TCKeepSource, MergesOverlappingAndAdjacentRanges)
{
	DrawnRanges ranges;
	ASSERT_TRUE(AddAndMerge(ranges, 100, 120));
	ASSERT_TRUE(AddAndMerge(ranges, 130, 140));
	ASSERT_TRUE(AddAndMerge(ranges, 120, 135));
	ASSERT_EQ(ranges.count, 1u);
	EXPECT_EQ(ranges.ranges[0].begin, 100u);
	EXPECT_EQ(ranges.ranges[0].end, 140u);
	DrawnRanges unordered;
	ASSERT_TRUE(AddAndMerge(unordered, 100, 110));
	ASSERT_TRUE(AddAndMerge(unordered, 80, 90));
	ASSERT_TRUE(AddAndMerge(unordered, 90, 100));
	ASSERT_EQ(unordered.count, 1u);
	EXPECT_EQ(unordered.ranges[0].begin, 80u);
	EXPECT_EQ(unordered.ranges[0].end, 110u);
}
TEST(TCKeepSource, OverflowRemovesWithoutMutatingList)
{
	DrawnRanges ranges;
	for (u32 i = 0; i < kRangeCapacity; i++)
		ASSERT_TRUE(AddAndMerge(ranges, i * 4, i * 4 + 1));
	const DrawnRanges before = ranges;
	EXPECT_FALSE(AddAndMerge(ranges, 100, 101));
	ASSERT_EQ(ranges.count, before.count);
	for (size_t i = 0; i < ranges.count; i++)
	{
		EXPECT_EQ(ranges.ranges[i].begin, before.ranges[i].begin);
		EXPECT_EQ(ranges.ranges[i].end, before.ranges[i].end);
	}
}
TEST(TCKeepSource, FlagOffAlwaysRemoves)
{
	u32 empty[kBlockCount / 32] = {};
	u32 full[kBlockCount / 32];
	for (u32& word : full)
		word = ~u32{0};
	EXPECT_FALSE(KeepOnDraw(false, empty, 0, 100));
	EXPECT_FALSE(KeepOnDraw(false, full, 0, 100));
	EXPECT_FALSE(KeepOnDraw(false, nullptr, 0, 100));
}
TEST(TCKeepSource, WrapAt4000ChecksBothSides)
{
	u32 valid[kBlockCount / 32] = {};
	valid[0] = 1;
	EXPECT_TRUE(AnyValid(valid, 0x3ff0, 0x4010));
	valid[0] = 0;
	valid[0x3fff >> 5] = 1u << 31;
	EXPECT_TRUE(AnyValid(valid, 0x3ff0, 0x4010));
	DrawnRanges ranges;
	ASSERT_TRUE(AddAndMerge(ranges, 0x3ff0, 0x4010));
	EXPECT_EQ(ranges.count, 2u);
	EXPECT_TRUE(Intersects(ranges, 0x3fff, 0x4000));
	EXPECT_TRUE(Intersects(ranges, 0, 1));
	EXPECT_TRUE(Intersects(ranges, 0x3fff, 0x4001));
	EXPECT_FALSE(Intersects(ranges, 0x10, 0x3ff0));
}
TEST(TCKeepSource, FullMemorySpanCoversEverything)
{
	u32 valid[kBlockCount / 32] = {};
	valid[4] = 1;
	EXPECT_TRUE(AnyValid(valid, 500, 500 + kBlockCount));
	DrawnRanges ranges;
	ASSERT_TRUE(AddAndMerge(ranges, 500, 500 + kBlockCount));
	EXPECT_TRUE(Intersects(ranges, 0, 1));
	EXPECT_TRUE(Intersects(ranges, 0x3fff, 0x4000));
	EXPECT_TRUE(Intersects(ranges, 100, 100 + kBlockCount));
}
TEST(TCKeepSource, EmptyRangeIsNoOp)
{
	u32 valid[kBlockCount / 32] = {};
	DrawnRanges ranges;
	EXPECT_FALSE(AnyValid(valid, 10, 10));
	EXPECT_TRUE(AddAndMerge(ranges, 10, 10));
	EXPECT_EQ(ranges.count, 0u);
	EXPECT_FALSE(Intersects(ranges, 10, 10));
}
TEST(TCKeepSource, PageAlignment)
{
	EXPECT_EQ(PageAlignedBegin(0x1a43), 0x1a40u);
	EXPECT_EQ(PageAlignedEnd(0x1c5b), 0x1c60u);
}
TEST(TCKeepSource, PageRangeWidensInclusiveSpan)
{
	EXPECT_EQ(PageRange(0x1a43, 0x1c5b).begin, 0x1a40u);
	EXPECT_EQ(PageRange(0x1a43, 0x1c5b).end, 0x1c60u);
	EXPECT_EQ(PageRange(0x40, 0x40).begin, 0x40u);
	EXPECT_EQ(PageRange(0x40, 0x40).end, 0x60u);
	EXPECT_EQ(PageRange(0x3fe5, 0x4003).begin, 0x3fe0u);
	EXPECT_EQ(PageRange(0x3fe5, 0x4003).end, 0x4020u);
}
TEST(TCKeepSource, PageRangeKeepDecisionCoversLastBlock)
{
	u32 valid[kBlockCount / 32] = {};
	valid[0x1c5f >> 5] |= 1u << (0x1c5f & 31);
	const BlockRange drawn = PageRange(0x1a43, 0x1c5b);
	EXPECT_FALSE(KeepOnDraw(true, valid, drawn.begin, drawn.end));
}
TEST(TCKeepSource, TekkenCase)
{
	u32 valid[kBlockCount / 32] = {};
	for (u32 block = 0xc4; block <= 0x1275; block++)
		valid[block >> 5] |= 1u << (block & 31);
	DrawnRanges ranges;
	const BlockRange drawn = PageRange(0x1a43, 0x1c5b);
	EXPECT_TRUE(KeepOnDraw(true, valid, drawn.begin, drawn.end));
	ASSERT_TRUE(AddAndMerge(ranges, drawn.begin, drawn.end));
	EXPECT_FALSE(Intersects(ranges, 0xc4, 0x1276));
	EXPECT_TRUE(Intersects(ranges, 0x1c00, 0x1c40));
}
