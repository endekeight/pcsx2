// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSTextureCacheSourceOrigin.h"

#include <gtest/gtest.h>

#include <cstring>
#include <set>
#include <string>

TEST(GSTextureCacheSourceOrigin, EnumNamesDistinctAndNonEmpty)
{
	{
		const GSTCSourceBranch branches[] = {
			GSTCSourceBranch::RtOffset,
			GSTCSourceBranch::Rt,
			GSTCSourceBranch::Plain,
		};
		std::set<std::string> seen;
		for (GSTCSourceBranch b : branches)
		{
			const char* name = GSTCSourceBranchName(b);
			ASSERT_NE(name, nullptr);
			EXPECT_GT(std::strlen(name), 0u);
			EXPECT_TRUE(seen.insert(name).second) << "Duplicate branch name: " << name;
		}
	}

	{
		const GSTCHashReason reasons[] = {
			GSTCHashReason::NotCalled,
			GSTCHashReason::Hit,
			GSTCHashReason::Inserted,
			GSTCHashReason::Replacement,
			GSTCHashReason::EarlyNoCache,
			GSTCHashReason::LateNoCache,
			GSTCHashReason::OutOfMemory,
		};
		std::set<std::string> seen;
		for (GSTCHashReason r : reasons)
		{
			const char* name = GSTCHashReasonName(r);
			ASSERT_NE(name, nullptr);
			EXPECT_GT(std::strlen(name), 0u);
			EXPECT_TRUE(seen.insert(name).second) << "Duplicate hash reason name: " << name;
		}
	}

	{
		const GSTCCacheRule rules[] = {
			GSTCCacheRule::None,
			GSTCCacheRule::Preload,
			GSTCCacheRule::Cache,
		};
		std::set<std::string> seen;
		for (GSTCCacheRule r : rules)
		{
			const char* name = GSTCCacheRuleName(r);
			ASSERT_NE(name, nullptr);
			EXPECT_GT(std::strlen(name), 0u);
			EXPECT_TRUE(seen.insert(name).second) << "Duplicate cache rule name: " << name;
		}
	}

	{
		const GSTCRemoveSite sites[] = {
			GSTCRemoveSite::None,
			GSTCRemoveSite::LookupRtExtent,
			GSTCRemoveSite::InvalRtDraw,
			GSTCRemoveSite::InvalRtHalf,
			GSTCRemoveSite::InvalHashOrNoPartial,
			GSTCRemoveSite::InvalRtInput,
			GSTCRemoveSite::TargetRemoved,
			GSTCRemoveSite::Aged,
			GSTCRemoveSite::RemoveAll,
			GSTCRemoveSite::Unknown,
		};
		std::set<std::string> seen;
		for (GSTCRemoveSite s : sites)
		{
			const char* name = GSTCRemoveSiteName(s);
			ASSERT_NE(name, nullptr);
			EXPECT_GT(std::strlen(name), 0u);
			EXPECT_TRUE(seen.insert(name).second) << "Duplicate remove site name: " << name;
		}
	}

	{
		const GSTCMaskVerdict verdicts[] = {
			GSTCMaskVerdict::Preserved,
			GSTCMaskVerdict::Written,
			GSTCMaskVerdict::NotApplicable,
		};
		std::set<std::string> seen;
		for (GSTCMaskVerdict v : verdicts)
		{
			const char* name = GSTCMaskVerdictName(v);
			ASSERT_NE(name, nullptr);
			EXPECT_GT(std::strlen(name), 0u);
			EXPECT_TRUE(seen.insert(name).second) << "Duplicate mask verdict name: " << name;
		}
	}

	{
		const GSTCOverlapVerdict verdicts[] = {
			GSTCOverlapVerdict::ReadOverlap,
			GSTCOverlapVerdict::ExtentOnly,
			GSTCOverlapVerdict::NoRead,
		};
		std::set<std::string> seen;
		for (GSTCOverlapVerdict v : verdicts)
		{
			const char* name = GSTCOverlapVerdictName(v);
			ASSERT_NE(name, nullptr);
			EXPECT_GT(std::strlen(name), 0u);
			EXPECT_TRUE(seen.insert(name).second) << "Duplicate overlap verdict name: " << name;
		}
	}
}

TEST(GSTextureCacheSourceOrigin, TrackedThreshold)
{
	EXPECT_FALSE(GSTCSourceOriginTracked(1048575));
	EXPECT_TRUE(GSTCSourceOriginTracked(1048576));
	EXPECT_TRUE(GSTCSourceOriginTracked(4194304));
}

TEST(GSTextureCacheSourceOrigin, FormatRecordExact)
{
	GSTCSourceOriginRecord rec{};
	rec.seq = 1;
	rec.gl = 159;
	rec.tbp = 0x2a00;
	rec.tbw = 16;
	rec.psm = 0x13;
	rec.tw = 10;
	rec.th = 10;
	rec.wms = 0;
	rec.wmt = 0;
	rec.region_minx = 0;
	rec.region_maxx = 0;
	rec.region_miny = 0;
	rec.region_maxy = 0;
	rec.width = 1024;
	rec.height = 1024;
	rec.bytes = 4194304;
	rec.fmt = 0;
	rec.paltex = 0;
	rec.pal = 256;
	rec.branch = GSTCSourceBranch::Plain;
	rec.hc = GSTCHashReason::EarlyNoCache;
	rec.cache_rule = GSTCCacheRule::Cache;
	rec.preload = 2;
	rec.force_temp = 0;
	rec.inval_pages = 3;
	rec.upload_blocks = 40;
	rec.updates = 2;
	rec.removed = 0;

	char buf[512];
	const int len = GSTCSourceOriginFormat(buf, sizeof(buf), rec);
	const char* expected =
		"GSTCSRCORIGIN: seq=1 gl=159 tbp=0x2a00 tbw=16 psm=0x13 tw=10 th=10 wms=0 wmt=0 region=0,0,0,0 size=1024x1024 bytes=4194304 fmt=0 paltex=0 pal=256 branch=plain hc=early_no_cache cache_rule=cache preload=2 force_temp=0 inval_pages=3 upload_blocks=40 updates=2 removed=0 site=none";
	EXPECT_STREQ(buf, expected);
	EXPECT_EQ(len, static_cast<int>(std::strlen(expected)));
}

TEST(GSTextureCacheSourceOrigin, FormatWindowExact)
{
	char buf[512];
	const int len = GSTCSourceOriginFormatWindow(buf, sizeof(buf), 120, 4, 3, 1, 50, 12, 2);
	const char* expected =
		"GSTCSRCORIGIN: window presents=120 tracked=4 created_ge1m=3 created_temp_ge1m=1 untracked_blocks=50 untracked_ge1m_blocks=12 preload=2";
	EXPECT_STREQ(buf, expected);
	EXPECT_EQ(len, static_cast<int>(std::strlen(expected)));
}

TEST(GSTextureCacheSourceOrigin, FormatRemovalsExact)
{
	u64 counts[static_cast<size_t>(GSTCRemoveSite::Count)] = {};
	for (size_t i = 1; i < static_cast<size_t>(GSTCRemoveSite::Count); ++i)
		counts[i] = static_cast<u64>(i);

	char buf[512];
	const int len = GSTCSourceOriginFormatRemovals(buf, sizeof(buf), "removed_ge1m", counts);
	const char* expected =
		"GSTCSRCORIGIN: removed_ge1m lookup_rt_extent=1 inval_rt_draw=2 inval_rt_half=3 inval_hash_or_nopartial=4 inval_rt_input=5 target_removed=6 aged=7 remove_all=8 unknown=9";
	EXPECT_STREQ(buf, expected);
	EXPECT_EQ(len, static_cast<int>(std::strlen(expected)));
}

TEST(GSTextureCacheSourceOrigin, FormatTruncation)
{
	GSTCSourceOriginRecord rec{};
	rec.seq = 1;
	rec.gl = 159;
	rec.tbp = 0x2a00;
	rec.tbw = 16;
	rec.psm = 0x13;
	rec.tw = 10;
	rec.th = 10;
	rec.width = 1024;
	rec.height = 1024;
	rec.bytes = 4194304;
	rec.pal = 256;
	rec.branch = GSTCSourceBranch::Plain;
	rec.hc = GSTCHashReason::EarlyNoCache;
	rec.cache_rule = GSTCCacheRule::Cache;
	rec.preload = 2;
	rec.inval_pages = 3;
	rec.upload_blocks = 40;
	rec.updates = 2;

	char full[512];
	const int full_len = GSTCSourceOriginFormat(full, sizeof(full), rec);

	char small_buf[16];
	std::memset(small_buf, 'X', sizeof(small_buf));
	const int trunc_len = GSTCSourceOriginFormat(small_buf, sizeof(small_buf), rec);
	EXPECT_EQ(trunc_len, full_len);
	EXPECT_EQ(small_buf[15], '\0');
	EXPECT_EQ(std::strncmp(small_buf, full, 15), 0);
}

TEST(GSTextureCacheSourceOrigin, DrawMaskVerdict)
{
	EXPECT_EQ(GSTCDrawMaskVerdict(0x00, 0x00000000u, 0x24), GSTCMaskVerdict::Written);

	EXPECT_EQ(GSTCDrawMaskVerdict(0x00, 0xFF000000u, 0x24), GSTCMaskVerdict::Preserved);
	EXPECT_EQ(GSTCDrawMaskVerdict(0x00, 0xFF000000u, 0x2C), GSTCMaskVerdict::Preserved);
	EXPECT_EQ(GSTCDrawMaskVerdict(0x00, 0xFF000000u, 0x1B), GSTCMaskVerdict::Preserved);

	EXPECT_EQ(GSTCDrawMaskVerdict(0x00, 0xF0000000u, 0x24), GSTCMaskVerdict::Written);
	EXPECT_EQ(GSTCDrawMaskVerdict(0x00, 0xF0000000u, 0x2C), GSTCMaskVerdict::Preserved);

	EXPECT_EQ(GSTCDrawMaskVerdict(0x00, 0x0F000000u, 0x24), GSTCMaskVerdict::Preserved);
	EXPECT_EQ(GSTCDrawMaskVerdict(0x00, 0x0F000000u, 0x2C), GSTCMaskVerdict::Written);

	EXPECT_EQ(GSTCDrawMaskVerdict(0x01, 0x00000000u, 0x24), GSTCMaskVerdict::Preserved);
	EXPECT_EQ(GSTCDrawMaskVerdict(0x30, 0x00000000u, 0x2C), GSTCMaskVerdict::Written);

	EXPECT_EQ(GSTCDrawMaskVerdict(0x02, 0x00000000u, 0x24), GSTCMaskVerdict::NotApplicable);
	EXPECT_EQ(GSTCDrawMaskVerdict(0x00, 0x00000000u, 0x13), GSTCMaskVerdict::NotApplicable);
}

TEST(GSTextureCacheSourceOrigin, FormatRtDrawExact)
{
	const u64 kind3[3] = {1, 20, 3};
	const u64 verdict3[3] = {15, 7, 2};
	char buf[512];
	const int len = GSTCSourceOriginFormatRtDraw(buf, sizeof(buf), kind3, verdict3);
	const char* expected =
		"GSTCSRCORIGIN: rtdraw_pal other=1 frame=20 depth=3 preserved=15 written=7 not_applicable=2";
	EXPECT_STREQ(buf, expected);
	EXPECT_EQ(len, static_cast<int>(std::strlen(expected)));
}

TEST(GSTextureCacheSourceOrigin, FormatRtDrawKeyExact)
{
	char buf[512];
	const int len = GSTCSourceOriginFormatRtDrawKey(buf, sizeof(buf), true, 0x30, 0x0f000000u, 42);
	const char* expected =
		"GSTCSRCORIGIN: rtdraw_key kind=depth psm=0x30 mask=0x0f000000 count=42";
	EXPECT_STREQ(buf, expected);
	EXPECT_EQ(len, static_cast<int>(std::strlen(expected)));
}

TEST(GSTextureCacheSourceOrigin, ReadOverlapVerdict)
{
	EXPECT_EQ(GSTCReadOverlapVerdict(0x100, 0x200, false, 0, 0), GSTCOverlapVerdict::NoRead);
	EXPECT_EQ(GSTCReadOverlapVerdict(0x100, 0x200, false, 0x180, 0x190), GSTCOverlapVerdict::NoRead);
	EXPECT_EQ(GSTCReadOverlapVerdict(0x100, 0x200, true, 0x180, 0x190), GSTCOverlapVerdict::ReadOverlap);
	EXPECT_EQ(GSTCReadOverlapVerdict(0x100, 0x200, true, 0x200, 0x210), GSTCOverlapVerdict::ReadOverlap);
	EXPECT_EQ(GSTCReadOverlapVerdict(0x100, 0x200, true, 0x0f0, 0x101), GSTCOverlapVerdict::ReadOverlap);
	EXPECT_EQ(GSTCReadOverlapVerdict(0x100, 0x200, true, 0x000, 0x100), GSTCOverlapVerdict::ReadOverlap);
	EXPECT_EQ(GSTCReadOverlapVerdict(0x100, 0x200, true, 0x201, 0x210), GSTCOverlapVerdict::ExtentOnly);
	EXPECT_EQ(GSTCReadOverlapVerdict(0x100, 0x200, true, 0x000, 0x0ff), GSTCOverlapVerdict::ExtentOnly);
	EXPECT_EQ(GSTCReadOverlapVerdict(0x150, 0x150, true, 0x150, 0x150), GSTCOverlapVerdict::ReadOverlap);
	EXPECT_EQ(GSTCReadOverlapVerdict(0x150, 0x150, true, 0x151, 0x151), GSTCOverlapVerdict::ExtentOnly);
}

TEST(GSTextureCacheSourceOrigin, FormatOverlapExact)
{
	const u64 verdict3[3] = {12, 34, 5};
	char buf[512];
	const int len = GSTCSourceOriginFormatOverlap(buf, sizeof(buf), verdict3);
	const char* expected =
		"GSTCSRCORIGIN: rtdraw_overlap read_overlap=12 extent_only=34 no_read=5";
	EXPECT_STREQ(buf, expected);
	EXPECT_EQ(len, static_cast<int>(std::strlen(expected)));
}

TEST(GSTextureCacheSourceOrigin, FormatOverlapKeyExact)
{
	char buf[512];
	const int len = GSTCSourceOriginFormatOverlapKey(
		buf, sizeof(buf), 0x100, 0x200, 0x050, 0x250, 0x180, 0x190, "read_overlap", 7);
	const char* expected =
		"GSTCSRCORIGIN: rtdraw_range draw=0x100-0x200 src=0x50-0x250 read=0x180-0x190 verdict=read_overlap count=7";
	EXPECT_STREQ(buf, expected);
	EXPECT_EQ(len, static_cast<int>(std::strlen(expected)));
}
