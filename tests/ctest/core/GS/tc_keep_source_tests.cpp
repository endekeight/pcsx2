// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSTextureCacheKeepSource.h"
#include "GS/GSLocalMemory.h"
#include <gtest/gtest.h>

using namespace GSTCKeepSource;

TEST(TCKeepSource, PageBitsSetTestClear)
{
	PageBits pages;
	EXPECT_FALSE(pages.Test(7));
	pages.Set(7);
	pages.Set(511);
	EXPECT_TRUE(pages.Test(7));
	EXPECT_TRUE(pages.Test(511));
	pages.Clear();
	EXPECT_FALSE(pages.Test(7));
	EXPECT_FALSE(pages.Test(511));
}

TEST(TCKeepSource, PageBitsWrapModulo512)
{
	PageBits pages;
	pages.Set(512 + 3);
	EXPECT_TRUE(pages.Test(3));
	EXPECT_TRUE(pages.Test(512 + 3));
	EXPECT_FALSE(pages.Test(4));
}

TEST(TCKeepSource, PageBitsAnyFlag)
{
	PageBits pages;
	EXPECT_FALSE(pages.any);
	pages.Set(0);
	EXPECT_TRUE(pages.any);
	pages.Clear();
	EXPECT_FALSE(pages.any);
}

TEST(TCKeepSource, NullValidCountsAsUploaded)
{
	EXPECT_TRUE(PageUploaded(nullptr, 7));
}

TEST(TCKeepSource, UploadedPageDetected)
{
	u32 valid[kPageCount] = {};
	valid[7] = 1u << 31;
	EXPECT_TRUE(PageUploaded(valid, 7));
	EXPECT_TRUE(PageUploaded(valid, 512 + 7));
	EXPECT_FALSE(PageUploaded(valid, 8));
}

TEST(TCKeepSource, TekkenCase)
{
	u32 valid[kPageCount] = {};
	for (u32 block = 0xc4; block <= 0x1275; block++)
		valid[block >> 5] |= 1u << (block & 31);
	PageBits drawn;
	for (u32 page = 0xd2; page <= 0xe2; page++)
	{
		EXPECT_FALSE(PageUploaded(valid, page));
		drawn.Set(page);
	}
	for (u32 page = 6; page <= 0x93; page++)
	{
		EXPECT_TRUE(PageUploaded(valid, page));
		EXPECT_FALSE(drawn.Test(page));
	}
	EXPECT_TRUE(drawn.Test(0xe0));
}

TEST(TCKeepSource, WrappedRectReachesPage32)
{
	GSLocalMemory memory;
	const GSOffset offset(GSLocalMemory::m_psm[PSMCT32].info, 0, 32, PSMCT32);
	bool found = false;
	offset.pageLooperForRect(GSVector4i(0, 0, 64, 544)).loopPages([&found](u32 page) {
		if (page == 32)
			found = true;
	});
	EXPECT_TRUE(found);
}
