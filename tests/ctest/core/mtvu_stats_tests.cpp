// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "MTVUStats.h"
#include "common/Threading.h"

#include <climits>

TEST(MTVUStatsTest, SizeBucketEdges)
{
	EXPECT_EQ(MTVUStats::SizeBucket(0), 0u);
	EXPECT_EQ(MTVUStats::SizeBucket(63), 0u);
	EXPECT_EQ(MTVUStats::SizeBucket(64), 1u);
	EXPECT_EQ(MTVUStats::SizeBucket(959), 14u);
	EXPECT_EQ(MTVUStats::SizeBucket(960), 15u);
	EXPECT_EQ(MTVUStats::SizeBucket(0xFFFFFFFFu), 15u);
}

TEST(MTVUStatsTest, ClassifyOldState)
{
	EXPECT_EQ(MTVUStats::ClassifyOldState(-3), MTVUStats::NotifyState::Dead);
	EXPECT_EQ(MTVUStats::ClassifyOldState(INT32_MIN), MTVUStats::NotifyState::Dead);
	EXPECT_EQ(MTVUStats::ClassifyOldState(-2), MTVUStats::NotifyState::Spinning);
	EXPECT_EQ(MTVUStats::ClassifyOldState(-1), MTVUStats::NotifyState::Sleeping);
	EXPECT_EQ(MTVUStats::ClassifyOldState(0), MTVUStats::NotifyState::Running0);
	EXPECT_EQ(MTVUStats::ClassifyOldState(2), MTVUStats::NotifyState::RunningN);
	EXPECT_EQ(MTVUStats::ClassifyOldState(1 << 30), MTVUStats::NotifyState::Running0);
	EXPECT_EQ(MTVUStats::ClassifyOldState((1 << 30) | 4), MTVUStats::NotifyState::RunningN);
}

TEST(MTVUStatsTest, NotifyGetOldStateMatchesNotify)
{
	Threading::WorkSema sema1;
	EXPECT_EQ(sema1.NotifyOfWorkGetOldState(), 0);
	EXPECT_EQ(sema1.NotifyOfWorkGetOldState(), 2);

	Threading::WorkSema sema2;
	sema2.NotifyOfWork();
	EXPECT_EQ(sema2.NotifyOfWorkGetOldState(), 2);
}
