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

TEST(TCKeepSource, CandidateExclusions)
{
	const KeepCandidate plain = {false, false, false, 0, 1, 1, 1};
	EXPECT_TRUE(KeepCandidateAllowed(plain));
	auto c = plain;
	c.target = true;
	EXPECT_FALSE(KeepCandidateAllowed(c));
	c = plain;
	c.repeating = true;
	EXPECT_FALSE(KeepCandidateAllowed(c));
	c = plain;
	c.from_hash_cache = true;
	EXPECT_FALSE(KeepCandidateAllowed(c));
	c = plain;
	c.complete_layers = 1;
	EXPECT_FALSE(KeepCandidateAllowed(c));
	c = plain;
	c.mipmap_levels = 0;
	EXPECT_FALSE(KeepCandidateAllowed(c));
	c.mipmap_levels = 2;
	EXPECT_FALSE(KeepCandidateAllowed(c));
	c = plain;
	c.source_tbw = 0;
	EXPECT_FALSE(KeepCandidateAllowed(c));
	c = plain;
	c.draw_bw = 0;
	EXPECT_FALSE(KeepCandidateAllowed(c));
}

TEST(TCKeepSource, RemoveOnDrawMatchesUpstreamWhenOff)
{
	EXPECT_TRUE(RemoveOnDraw(false, false));
	EXPECT_TRUE(RemoveOnDraw(false, true));
	EXPECT_FALSE(RemoveOnDraw(true, true));
	EXPECT_TRUE(RemoveOnDraw(true, false));
}

TEST(TCKeepSource, DrawDecisionTekken)
{
	GSLocalMemory memory;
	u32 valid[kPageCount] = {};
	for (u32 block = 0xc4; block <= 0x1275; block++)
		valid[block >> 5] |= 1u << (block & 31);
	const GSOffset draw(GSLocalMemory::m_psm[PSMZ16S].info, 0x1a40, 10, PSMZ16S);
	const GSVector2i& dp = GSLocalMemory::m_psm[PSMZ16S].pgs;
	// 7 by 2 pages at stride 10: pages 0xd2..0xd8 and 0xdc..0xe2.
	const GSVector4i draw_rect(0, 0, 7 * dp.x, 2 * dp.y);
	auto draw_break = [&](auto&& fn) { draw.pageLooperForRect(draw_rect).loopPagesWithBreak(fn); };
	EXPECT_FALSE(AnyPageUploaded(valid, draw_break));
	PageBits drawn;
	RecordPages(drawn, [&](auto&& fn) { draw.pageLooperForRect(draw_rect).loopPages(fn); });
	const GSOffset read(GSLocalMemory::m_psm[PSMT4HL].info, 0, 10, PSMT4HL);
	const GSVector4i full(0, 0, 1024, 1024);
	EXPECT_TRUE(AnyPageDrawn(drawn, [&](auto&& fn) { read.pageLooperForRect(full).loopPagesWithBreak(fn); }));
	const GSVector2i& rp = GSLocalMemory::m_psm[PSMT4HL].pgs;
	// Ten pages per row for ten rows gives pages 0..99, below page 0xd2.
	const GSVector4i low(0, 0, 10 * rp.x, 10 * rp.y);
	EXPECT_FALSE(AnyPageDrawn(drawn, [&](auto&& fn) { read.pageLooperForRect(low).loopPagesWithBreak(fn); }));
}

TEST(TCKeepSource, PageLooperCoversBlockUploads)
{
	GSLocalMemory memory;
	const u32 psms[] = {PSMCT32, PSMCT16, PSMT8, PSMT4, PSMT4HL, PSMZ32, PSMZ16S};
	const u32 widths[] = {1, 2, 10, 32};
	const u32 bases[] = {0, 24, 0x3f00};
	const GSVector4i rects[] = {{0, 0, 64, 64}, {8, 24, 72, 96}, {0, 0, 1024, 1024}, {0, 0, 64, 544}};
	for (u32 psm : psms)
		for (u32 bw : widths)
			for (u32 bp : bases)
				for (const GSVector4i& rect : rects)
				{
					const GSOffset off(GSLocalMemory::m_psm[psm].info, bp, bw, psm);
					PageBits visited;
					off.pageLooperForRect(rect).loopPages([&](u32 page) { visited.Set(page); });
					PageBits uploaded;
					const GSVector2i& bs = GSLocalMemory::m_psm[psm].bs;
					const GSVector4i r = rect.ralign<Align_Outside>(bs);
					GSOffset::BNHelper bn = off.bnMulti(r.left, r.top);
					for (int y = r.top; y < r.bottom; y += bs.y, bn.nextBlockY())
						for (int x = r.left; x < r.right; x += bs.x, bn.nextBlockX())
							uploaded.Set(bn.value() >> 5);
					for (u32 page = 0; page < kPageCount; page++)
						if (uploaded.Test(page))
							EXPECT_TRUE(visited.Test(page)) << "psm=" << psm << " bw=" << bw << " bp=" << bp
															<< " rect=(" << rect.left << "," << rect.top << "," << rect.right << "," << rect.bottom << ") page=" << page;
				}
}
