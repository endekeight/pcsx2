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
	EXPECT_TRUE(KeepCandidateAllowed(c));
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

TEST(TCKeepSource, RepeatingUploadRecordsMemoryPages)
{
	GSLocalMemory memory;
	const GSOffset off(GSLocalMemory::m_psm[PSMT4HL].info, 0, 10, PSMT4HL);
	const GSOffset draw(GSLocalMemory::m_psm[PSMZ16S].info, 0x1a40, 10, PSMZ16S);
	const GSVector2i& bs = GSLocalMemory::m_psm[PSMT4HL].bs;
	const GSVector2i& p = GSLocalMemory::m_psm[PSMT4HL].pgs;
	const GSVector2i& dp = GSLocalMemory::m_psm[PSMZ16S].pgs;
	const GSVector4i draw_rect(0, 0, 7 * dp.x, 2 * dp.y);
	auto draw_loop = [&](auto&& fn) { draw.pageLooperForRect(draw_rect).loopPagesWithBreak(fn); };
	auto check = [&](const GSVector4i& rect, bool hit) {
		PageBits uploaded, visited;
		GSOffset::BNHelper bn = off.bnMulti(rect.left, rect.top);
		for (int y = rect.top; y < rect.bottom; y += bs.y, bn.nextBlockY())
			for (int x = rect.left; x < rect.right; x += bs.x, bn.nextBlockX())
				uploaded.Set(bn.value() >> 5);
		off.pageLooperForRect(rect).loopPages([&](u32 page) { visited.Set(page); });
		for (u32 page = 0; page < kPageCount; page++)
			EXPECT_EQ(uploaded.Test(page), visited.Test(page)) << "page=" << page;
		EXPECT_EQ(AnyPageDrawn(uploaded, draw_loop), hit);
	};
	// 1024 pixels span 16 pages at stride 10. The first 20 rows end at
	// page 19 * 10 + 15 = 205, below draw page 0x1a40 >> 5 = 0xd2.
	check(GSVector4i(0, 0, 1024, 20 * p.y), false);
	check(GSVector4i(0, 0, 1024, 23 * p.y), true);
}

TEST(TCKeepSource, RecordPagesAccumulatesAcrossDraws)
{
	GSLocalMemory memory;
	const GSVector2i& p = GSLocalMemory::m_psm[PSMZ16S].pgs;
	// Each draw covers 7 by 2 pages. With stride 10, draw 1 covers 0xd2..0xd8 and 0xdc..0xe2;
	// bp 0x2000 is page 0x100, so draw 2 covers 0x100..0x106 and 0x10a..0x110.
	const GSVector4i draw_rect(0, 0, 7 * p.x, 2 * p.y);
	const GSOffset draw1(GSLocalMemory::m_psm[PSMZ16S].info, 0x1a40, 10, PSMZ16S);
	const GSOffset draw2(GSLocalMemory::m_psm[PSMZ16S].info, 0x2000, 10, PSMZ16S);
	const GSOffset low(GSLocalMemory::m_psm[PSMZ16S].info, 0, 10, PSMZ16S);
	PageBits drawn;
	RecordPages(drawn, [&](auto&& fn) { draw1.pageLooperForRect(draw_rect).loopPages(fn); });
	RecordPages(drawn, [&](auto&& fn) { draw2.pageLooperForRect(draw_rect).loopPages(fn); });
	EXPECT_TRUE(RemoveOnRead(drawn, 10, false, [&](auto&& fn) { draw1.pageLooperForRect(draw_rect).loopPagesWithBreak(fn); }));
	EXPECT_TRUE(RemoveOnRead(drawn, 10, false, [&](auto&& fn) { draw2.pageLooperForRect(draw_rect).loopPagesWithBreak(fn); }));
	EXPECT_FALSE(RemoveOnRead(drawn, 10, false, [&](auto&& fn) { low.pageLooperForRect(draw_rect).loopPagesWithBreak(fn); }));
}

TEST(TCKeepSource, AnyPageUploadedFindsUploadedPage)
{
	GSLocalMemory memory;
	u32 valid[kPageCount] = {};
	valid[0xe0] = 1;
	const GSOffset read(GSLocalMemory::m_psm[PSMT4HL].info, 0, 10, PSMT4HL);
	const GSVector2i& p = GSLocalMemory::m_psm[PSMT4HL].pgs;
	// These rectangles cover pages 0xe0 and 0, respectively.
	const GSVector4i hit(4 * p.x, 22 * p.y, 5 * p.x, 23 * p.y);
	const GSVector4i miss(0, 0, p.x, p.y);
	EXPECT_TRUE(AnyPageUploaded(valid, [&](auto&& fn) { read.pageLooperForRect(hit).loopPagesWithBreak(fn); }));
	EXPECT_FALSE(AnyPageUploaded(valid, [&](auto&& fn) { read.pageLooperForRect(miss).loopPagesWithBreak(fn); }));
}

TEST(TCKeepSource, AnyPageDrawnFalseWhenNothingRecorded)
{
	GSLocalMemory memory;
	PageBits drawn;
	drawn.words[0] = 1;
	const GSOffset read(GSLocalMemory::m_psm[PSMT4HL].info, 0, 10, PSMT4HL);
	const GSVector2i& p = GSLocalMemory::m_psm[PSMT4HL].pgs;
	const GSVector4i rect(0, 0, p.x, p.y); // Page 0.
	EXPECT_FALSE(AnyPageDrawn(drawn, [&](auto&& fn) { read.pageLooperForRect(rect).loopPagesWithBreak(fn); }));
}

TEST(TCKeepSource, RemoveOnReadRules)
{
	GSLocalMemory memory;
	const GSOffset read(GSLocalMemory::m_psm[PSMT4HL].info, 0, 10, PSMT4HL);
	const GSVector2i& p = GSLocalMemory::m_psm[PSMT4HL].pgs;
	// These rectangles cover pages 0xe0 and 0, respectively.
	const GSVector4i hit(4 * p.x, 22 * p.y, 5 * p.x, 23 * p.y);
	const GSVector4i miss(0, 0, p.x, p.y);
	auto hit_loop = [&](auto&& fn) { read.pageLooperForRect(hit).loopPagesWithBreak(fn); };
	auto miss_loop = [&](auto&& fn) { read.pageLooperForRect(miss).loopPagesWithBreak(fn); };
	PageBits drawn;
	EXPECT_FALSE(RemoveOnRead(drawn, 0, false, hit_loop));
	drawn.Set(0xe0);
	EXPECT_TRUE(RemoveOnRead(drawn, 0, false, hit_loop));
	EXPECT_FALSE(RemoveOnRead(drawn, read.bw(), true, hit_loop));
	EXPECT_TRUE(RemoveOnRead(drawn, read.bw(), false, hit_loop));
	EXPECT_FALSE(RemoveOnRead(drawn, read.bw(), false, miss_loop));
}

TEST(TCKeepSource, DrawThenReadSequence)
{
	GSLocalMemory memory;
	u32 valid[kPageCount] = {};
	for (u32 block = 0xc4; block <= 0x1275; block++)
		valid[block >> 5] |= 1u << (block & 31);
	const GSOffset draw(GSLocalMemory::m_psm[PSMZ16S].info, 0x1a40, 10, PSMZ16S);
	const GSVector2i& dp = GSLocalMemory::m_psm[PSMZ16S].pgs;
	// Pages 0xd2..0xd8 and 0xdc..0xe2.
	const GSVector4i draw_rect(0, 0, 7 * dp.x, 2 * dp.y);
	auto draw_loop = [&](auto&& fn) { draw.pageLooperForRect(draw_rect).loopPagesWithBreak(fn); };
	const KeepCandidate candidate = {false, false, false, 0, 1, 10, 10};
	const bool eligible = KeepCandidateAllowed(candidate) && !AnyPageUploaded(valid, draw_loop);
	ASSERT_TRUE(eligible);
	EXPECT_FALSE(RemoveOnDraw(true, eligible));
	PageBits drawn;
	RecordPages(drawn, [&](auto&& fn) { draw.pageLooperForRect(draw_rect).loopPages(fn); });
	const GSOffset read(GSLocalMemory::m_psm[PSMT4HL].info, 0, 10, PSMT4HL);
	const GSVector2i& p = GSLocalMemory::m_psm[PSMT4HL].pgs;
	// Read A covers pages 0..99; read B covers page 0xe0.
	const GSVector4i read_a(0, 0, 10 * p.x, 10 * p.y);
	const GSVector4i read_b(4 * p.x, 22 * p.y, 5 * p.x, 23 * p.y);
	EXPECT_FALSE(RemoveOnRead(drawn, read.bw(), read_a.rempty(), [&](auto&& fn) { read.pageLooperForRect(read_a).loopPagesWithBreak(fn); }));
	EXPECT_TRUE(RemoveOnRead(drawn, read.bw(), read_b.rempty(), [&](auto&& fn) { read.pageLooperForRect(read_b).loopPagesWithBreak(fn); }));
	// This separate draw covers uploaded page 0xa.
	const GSVector4i uploaded(0, p.y, p.x, 2 * p.y);
	EXPECT_TRUE(AnyPageUploaded(valid, [&](auto&& fn) { read.pageLooperForRect(uploaded).loopPagesWithBreak(fn); }));
	EXPECT_TRUE(RemoveOnDraw(true, false));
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
