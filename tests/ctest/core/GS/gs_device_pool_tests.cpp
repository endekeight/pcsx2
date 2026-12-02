// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/Renderers/Common/GSDevicePool.h"

#include <gtest/gtest.h>

TEST(GSDevicePool, FlagOffKeepsUpstreamDecision)
{
	EXPECT_TRUE(GSPoolTakeFallback(false, true, true));
	EXPECT_TRUE(GSPoolTakeFallback(false, true, false));
	EXPECT_TRUE(GSPoolTakeFallback(false, false, true));
	EXPECT_TRUE(GSPoolTakeFallback(false, false, false));
}

TEST(GSDevicePool, FlagOnSkipsBusyTextureOnly)
{
	EXPECT_FALSE(GSPoolTakeFallback(true, true, true));
	EXPECT_TRUE(GSPoolTakeFallback(true, true, false));
	EXPECT_TRUE(GSPoolTakeFallback(true, false, true));
	EXPECT_TRUE(GSPoolTakeFallback(true, false, false));
}

TEST(GSDevicePool, SmallTextureNotCountedButMarksTracked)
{
	GSPoolFallbackStats::Tracker tracker;
	const int tex_a = 1;
	const int tex_b = 2;

	tracker.OnFetch(&tex_a, GSPoolFallbackStats::kLargeBytes - 1, true, false);
	tracker.OnFetch(&tex_b, 512 * 1024, false, true);

	EXPECT_TRUE(tracker.IsMarked(&tex_a));
	EXPECT_FALSE(tracker.IsMarked(&tex_b));

	tracker.OnWait(&tex_a, 1.25);
	tracker.OnWait(&tex_b, 0.50);

	// Clearing small texture mark via non-fallback refetch works too.
	tracker.OnFetch(&tex_a, 1024, false, false);
	EXPECT_FALSE(tracker.IsMarked(&tex_a));

	std::vector<std::string> lines;
	for (std::uint64_t f = 0; f < GSPoolFallbackStats::kWindowFrames; ++f)
		lines = tracker.OnFrame(10, 2 * 1048576ULL);

	ASSERT_EQ(lines.size(), 1u);
	EXPECT_EQ(
		lines[0],
		"GSPOOLFB: frames=120 fetches=0 fallback_reached=0 fallback_busy=0 fallback_skipped=0 created=0 pool=10 pool_mib=2.0 waits=2 waits_fallback=1 wait_ms_total=1.750 wait_ms_fallback=1.250");
}

TEST(GSDevicePool, FallbackMarkWaitAttributionAndClears)
{
	GSPoolFallbackStats::Tracker tracker;
	const int tex_a = 1;
	const int tex_b = 2;
	const int tex_c = 3;

	tracker.OnFetch(&tex_a, GSPoolFallbackStats::kLargeBytes, true, false);
	tracker.OnFetch(&tex_b, GSPoolFallbackStats::kLargeBytes, true, false);
	tracker.OnFetch(&tex_c, GSPoolFallbackStats::kLargeBytes, false, true);

	EXPECT_TRUE(tracker.IsMarked(&tex_a));
	EXPECT_TRUE(tracker.IsMarked(&tex_b));
	EXPECT_FALSE(tracker.IsMarked(&tex_c));

	tracker.OnWait(&tex_a, 2.5);
	tracker.OnWait(&tex_c, 1.0);

	// Non-fallback refetch clears mark.
	tracker.OnFetch(&tex_a, GSPoolFallbackStats::kLargeBytes, false, false);
	EXPECT_FALSE(tracker.IsMarked(&tex_a));
	tracker.OnWait(&tex_a, 0.75);

	// OnRecycle clears mark.
	tracker.OnRecycle(&tex_b);
	EXPECT_FALSE(tracker.IsMarked(&tex_b));
	tracker.OnWait(&tex_b, 0.25);

	std::vector<std::string> lines;
	for (std::uint64_t f = 0; f < GSPoolFallbackStats::kWindowFrames; ++f)
		lines = tracker.OnFrame(3, 3 * 1048576ULL);

	ASSERT_EQ(lines.size(), 1u);
	EXPECT_EQ(
		lines[0],
		"GSPOOLFB: frames=120 fetches=4 fallback_reached=0 fallback_busy=0 fallback_skipped=0 created=1 pool=3 pool_mib=3.0 waits=4 waits_fallback=1 wait_ms_total=4.500 wait_ms_fallback=2.500");
}

TEST(GSDevicePool, OnFrameWindowingFormatResetAndMarkSurvival)
{
	GSPoolFallbackStats::Tracker tracker;
	const int tex_marked = 10;

	tracker.OnFallbackReached();
	tracker.OnFallbackBusy();
	tracker.OnFallbackBusy();
	tracker.OnFallbackSkipped();
	tracker.OnFetch(&tex_marked, GSPoolFallbackStats::kLargeBytes * 2, true, false);
	tracker.OnWait(&tex_marked, 3.125);

	for (std::uint64_t f = 1; f < GSPoolFallbackStats::kWindowFrames; ++f)
	{
		EXPECT_TRUE(tracker.OnFrame(300, 157286400ULL).empty());
	}

	const std::vector<std::string> first_window = tracker.OnFrame(301, 157286400ULL);
	ASSERT_EQ(first_window.size(), 1u);
	EXPECT_EQ(
		first_window[0],
		"GSPOOLFB: frames=120 fetches=1 fallback_reached=1 fallback_busy=2 fallback_skipped=1 created=0 pool=301 pool_mib=150.0 waits=1 waits_fallback=1 wait_ms_total=3.125 wait_ms_fallback=3.125");

	// Mark survives window reset.
	EXPECT_TRUE(tracker.IsMarked(&tex_marked));

	// Second window counts only new events, plus mark from first window still attributes waits.
	tracker.OnWait(&tex_marked, 0.875);
	for (std::uint64_t f = 1; f < GSPoolFallbackStats::kWindowFrames; ++f)
	{
		EXPECT_TRUE(tracker.OnFrame(42, 5242880ULL).empty());
	}

	const std::vector<std::string> second_window = tracker.OnFrame(42, 5242880ULL);
	ASSERT_EQ(second_window.size(), 1u);
	EXPECT_EQ(
		second_window[0],
		"GSPOOLFB: frames=120 fetches=0 fallback_reached=0 fallback_busy=0 fallback_skipped=0 created=0 pool=42 pool_mib=5.0 waits=1 waits_fallback=1 wait_ms_total=0.875 wait_ms_fallback=0.875");
}
