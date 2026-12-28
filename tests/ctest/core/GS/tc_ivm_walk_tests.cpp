// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSTextureCacheFastLookup.h"
#include "GS/GSTextureCacheKeepSource.h"
#include "GS/GSLocalMemory.h"
#include "GS/GSUtil.h"
#include <algorithm>
#include <array>
#include <gtest/gtest.h>
#include <set>
#include <vector>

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

TEST(TCIvmWalk, SharesBitsMatchesGSUtil)
{
	for (u32 a = 0; a < 64; a++)
	{
		const u32* ptr = GSUtil::HasSharedBitsPtr(a);
		for (u32 b = 0; b < 64; b++)
		{
			EXPECT_EQ(SharesBits(ptr, b), GSUtil::HasSharedBits(a, b));
			EXPECT_EQ((100u == 100u) && SharesBits(ptr, b), GSUtil::HasSharedBits(100u, a, 100u, b));
			EXPECT_EQ((100u == 101u) && SharesBits(ptr, b), GSUtil::HasSharedBits(100u, a, 101u, b));
		}
	}
}

TEST(TCIvmWalk, DrawHitsSourceMatchesOriginalExpression)
{
	const std::array<u32, 4> psms = {PSMCT32, PSMCT16, PSMT8, PSMT8H};
	for (u32 draw_psm : psms)
	{
		const u32* ptr = GSUtil::HasSharedBitsPtr(draw_psm);
		for (u32 src_psm : psms)
		{
			for (bool target : {false, true})
			{
				for (u32 draw_bp : {32u, 64u})
				{
					for (u32 from_target_bp : {32u, 64u})
					{
						for (u32 start_bp : {40u, 50u, 60u})
						{
							for (u32 end_bp : {40u, 45u, 55u, 65u})
							{
								const u32 source_bp = 40u;
								const u32 source_end = 60u;
								bool end_called = false;
								const DrawSourceOverlap d = {
									ptr,
									src_psm,
									target,
									draw_bp,
									start_bp,
									end_bp,
									from_target_bp,
									source_bp,
								};
								const bool got = DrawHitsSource(d, [&]() {
									end_called = true;
									return source_end;
								});
								const bool expected =
									(GSUtil::HasSharedBits(draw_psm, src_psm) && (end_bp > source_bp && start_bp < source_end) && !target) ||
									(GSUtil::HasSharedBits(draw_bp, draw_psm, from_target_bp, src_psm) && target);
								EXPECT_EQ(got, expected);
								if (target || !GSUtil::HasSharedBits(draw_psm, src_psm) || end_bp <= source_bp)
									EXPECT_FALSE(end_called);
							}
						}
					}
				}
			}
		}
	}
}

TEST(TCIvmWalk, VisitOnceMatchesPerPageModel)
{
	struct ModelSource
	{
		u32 id;
		u32 psm;
		bool target;
		u32 from_target_bp;
		u32 bp;
		u32 end_bp;
		bool keep;
		u64 stamp = 0;
	};

	std::vector<ModelSource> sources = {
		{0, PSMCT32, false, 0, 10, 80, false, 0}, // spans multiple pages, removed
		{1, PSMCT32, false, 0, 10, 80, true, 0},  // spans multiple pages, kept
		{2, PSMT8H, false, 0, 10, 80, false, 0},  // format mismatch with PSMCT24
		{3, PSMCT32, true, 32, 0, 96, false, 0},  // target hit
		{4, PSMCT32, true, 96, 0, 96, false, 0},  // target miss
	};

	std::array<std::vector<u32>, 4> pages;
	pages[0] = {0, 1, 2, 3, 4};
	pages[1] = {0, 1, 2, 3};
	pages[2] = {1, 3, 4};
	pages[3] = {0, 4};

	auto run_sim = [&](bool visit_once) {
		std::vector<ModelSource> s = sources;
		auto p = pages;
		u64 serial = 0;
		struct Draw
		{
			u32 bp, start_bp, end_bp, psm;
		};
		const std::array<Draw, 2> draws = {{{32, 32, 64, PSMCT24}, {96, 96, 128, PSMCT24}}};
		std::vector<u32> removed;
		for (const auto& dr : draws)
		{
			serial++;
			const u32* ptr = GSUtil::HasSharedBitsPtr(dr.psm);
			for (auto& list : p)
			{
				for (size_t idx = 0; idx < list.size();)
				{
					ModelSource& src = s[list[idx]];
					if (visit_once)
					{
						if (src.stamp == serial)
						{
							idx++;
							continue;
						}
						src.stamp = serial;
					}
					const DrawSourceOverlap d = {ptr, src.psm, src.target, dr.bp, dr.start_bp, dr.end_bp, src.from_target_bp, src.bp};
					if (DrawHitsSource(d, [&]() { return src.end_bp; }))
					{
						if (!visit_once)
						{
							if (src.stamp == serial)
							{
								idx++;
								continue;
							}
							src.stamp = serial;
						}
						if (src.keep)
						{
							idx++;
							continue;
						}
						removed.push_back(src.id);
						for (auto& plist : p)
							std::erase(plist, src.id);
						continue;
					}
					idx++;
				}
			}
		}
		std::set<u32> kept;
		for (const auto& plist : p)
			for (u32 id : plist)
				kept.insert(id);
		return std::pair{removed, kept};
	};

	const auto [rem_once, kept_once] = run_sim(true);
	const auto [rem_orig, kept_orig] = run_sim(false);
	EXPECT_EQ(rem_once, rem_orig);
	EXPECT_EQ(kept_once, kept_orig);
	EXPECT_EQ(rem_once, (std::vector<u32>{0, 3, 4}));
	EXPECT_EQ(kept_once, (std::set<u32>{1, 2}));
}

TEST(TCIvmWalk, VisitOnceMatchesPerPageModelExtended)
{
	struct ModelSource
	{
		u32 id;
		u32 psm;
		bool target;
		u32 from_target_bp;
		u32 bp;
		u32 end_bp;
		bool keep;
		u64 stamp = 0;
		PageBits drawn_pages;
	};

	const std::vector<ModelSource> initial_sources = {
		{0, PSMCT32, false, 0, 10, 80, true, 0, {}},  // kept, spans wrapped pages
		{1, PSMT8H, false, 0, 10, 130, false, 0, {}},  // format mismatch on draw 0, mutated to PSMCT32 before draw 1
		{2, PSMCT32, true, 32, 0, 96, false, 0, {}},  // target hit
		{3, PSMCT32, false, 0, 32, 80, false, 0, {}}, // half-target hit on draw 0
		{4, PSMCT32, false, 0, 96, 128, false, 0, {}}, // half-target miss on draw 0, hit on draw 1
	};

	std::array<std::vector<u32>, kPageCount> initial_pages;
	// Pages wrapping past 511: 510, 511, 512 (% 512 == 0), 513 (% 512 == 1).
	initial_pages[510] = {0, 1, 2};
	initial_pages[511] = {0, 1};
	initial_pages[0] = {0, 2};
	initial_pages[1] = {1, 2};
	const std::vector<u32> initial_half_targets = {3, 4};

	auto run_sim = [&](bool visit_once) {
		std::vector<ModelSource> s = initial_sources;
		auto p = initial_pages;
		auto half_targets = initial_half_targets;
		u64 serial = 0;

		struct Draw
		{
			u32 bp, start_bp, end_bp, psm;
			std::vector<u32> walk_pages;
		};
		const std::array<Draw, 2> draws = {{
			{32, 32, 64, PSMCT24, {510, 511, 512, 513}},
			{96, 96, 128, PSMCT24, {510, 511, 512, 513}},
		}};
		std::vector<u32> removed;

		for (size_t draw_idx = 0; draw_idx < draws.size(); draw_idx++)
		{
			if (draw_idx == 1)
			{
				// Source created between two calls with stamp 0.
				const u32 new_id = static_cast<u32>(s.size());
				s.push_back({new_id, PSMCT32, false, 0, 90, 130, true, 0, {}});
				p[511].push_back(new_id);
				p[0].push_back(new_id);

				// Existing source whose format changes between two calls.
				s[1].psm = PSMCT32;
			}

			const auto& dr = draws[draw_idx];
			serial++;
			const u32* ptr = GSUtil::HasSharedBitsPtr(dr.psm);

			for (size_t page_idx = 0; page_idx < dr.walk_pages.size(); page_idx++)
			{
				const u32 raw_page = dr.walk_pages[page_idx];
				auto& list = p[raw_page % kPageCount];
				for (size_t idx = 0; idx < list.size();)
				{
					ModelSource& src = s[list[idx]];
					if (visit_once)
					{
						if (src.stamp == serial)
						{
							idx++;
							continue;
						}
						src.stamp = serial;
					}
					const DrawSourceOverlap d = {ptr, src.psm, src.target, dr.bp, dr.start_bp, dr.end_bp, src.from_target_bp, src.bp};
					if (DrawHitsSource(d, [&]() { return src.end_bp; }))
					{
						if (!visit_once)
						{
							if (src.stamp == serial)
							{
								idx++;
								continue;
							}
							src.stamp = serial;
						}
						if (src.keep)
						{
							RecordPages(src.drawn_pages, [&](auto&& fn) {
								for (u32 pg : dr.walk_pages)
									fn(pg);
							});
							idx++;
							continue;
						}
						removed.push_back(src.id);
						for (auto& plist : p)
							std::erase(plist, src.id);
						continue;
					}
					idx++;
				}

				if (!visit_once || page_idx == 0)
				{
					for (size_t hidx = 0; hidx < half_targets.size();)
					{
						ModelSource& src = s[half_targets[hidx]];
						const bool half_hit = (src.bp == dr.bp) && SharesBits(ptr, src.psm);
						if (half_hit)
						{
							removed.push_back(src.id);
							half_targets.erase(half_targets.begin() + hidx);
							continue;
						}
						hidx++;
					}
				}
			}
		}

		std::set<u32> kept;
		for (const auto& plist : p)
			for (u32 id : plist)
				kept.insert(id);
		std::vector<std::array<u32, kPageCount / 32>> drawn_words;
		for (const auto& src : s)
			drawn_words.push_back(src.drawn_pages.words);
		return std::tuple{removed, kept, half_targets, drawn_words};
	};

	const auto [rem_once, kept_once, half_once, drawn_once] = run_sim(true);
	const auto [rem_orig, kept_orig, half_orig, drawn_orig] = run_sim(false);
	EXPECT_EQ(rem_once, rem_orig);
	EXPECT_EQ(kept_once, kept_orig);
	EXPECT_EQ(half_once, half_orig);
	EXPECT_EQ(drawn_once, drawn_orig);
	EXPECT_EQ(rem_once, (std::vector<u32>{2, 3, 1, 4}));
	EXPECT_EQ(kept_once, (std::set<u32>{0, 5}));
	EXPECT_TRUE(half_once.empty());
	// Kept source 0 hit on draw 0 (pages 510, 511, 512->0, 513->1); source 5 created before draw 1 and hit on draw 1.
	EXPECT_TRUE(drawn_once[0][510 / 32] & (1u << (510 % 32)));
	EXPECT_TRUE(drawn_once[0][0] & 1u);
	EXPECT_TRUE(drawn_once[0][0] & 2u);
	EXPECT_TRUE(drawn_once[5][511 / 32] & (1u << (511 % 32)));
	EXPECT_TRUE(drawn_once[5][0] & 1u);
}
