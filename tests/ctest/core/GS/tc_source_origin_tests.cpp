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
		"GSTCSRCORIGIN: seq=1 gl=159 tbp=0x2a00 tbw=16 psm=0x13 tw=10 th=10 wms=0 wmt=0 region=0,0,0,0 size=1024x1024 bytes=4194304 fmt=0 paltex=0 pal=256 branch=plain hc=early_no_cache cache_rule=cache preload=2 force_temp=0 inval_pages=3 upload_blocks=40 updates=2 removed=0";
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
