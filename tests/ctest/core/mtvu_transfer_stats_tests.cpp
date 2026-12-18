// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "MTVUTransferStats.h"

using namespace MTVUTransferStats;

TEST(MTVUTransferStatsTest, HistBucketEdges)
{
	EXPECT_EQ(HistBucket(1), 0u);
	EXPECT_EQ(HistBucket(2), 1u);
	EXPECT_EQ(HistBucket(3), 2u);
	EXPECT_EQ(HistBucket(4), 2u);
	EXPECT_EQ(HistBucket(5), 3u);
	EXPECT_EQ(HistBucket(8), 3u);
	EXPECT_EQ(HistBucket(9), 4u);
	EXPECT_EQ(HistBucket(16), 4u);
	EXPECT_EQ(HistBucket(17), 5u);
	EXPECT_EQ(HistBucket(1000), 5u);
}

TEST(MTVUTransferStatsTest, TransferEndFlushesOncePerTransfer)
{
	Recorder r;

	r.SetCaller(CALLER_DMA_CHAIN);
	r.BeginTransfer();
	r.OnUnpack();
	r.OnUnpack();
	r.OnUnpack();
	r.EndTransfer();

	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_transfer.hist[2], 1u);
	EXPECT_EQ(r.c.per_transfer.pending, 0u);

	r.SetCaller(CALLER_DMA_CHAIN);
	r.BeginTransfer();
	r.EndTransfer();

	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.transfers[CALLER_DMA_CHAIN], 2u);
	EXPECT_EQ(r.c.transfers_with_unpack[CALLER_DMA_CHAIN], 1u);
}

TEST(MTVUTransferStatsTest, CallerNameAppliesToOneTransfer)
{
	Recorder r;

	r.SetCaller(CALLER_FIFO);
	r.BeginTransfer();
	r.EndTransfer();

	r.BeginTransfer();
	r.EndTransfer();

	EXPECT_EQ(r.c.transfers[CALLER_FIFO], 1u);
	EXPECT_EQ(r.c.transfers[CALLER_OTHER], 1u);
}

TEST(MTVUTransferStatsTest, KickInsideTransferSplitsTheBatch)
{
	Recorder r;

	r.BeginTransfer();
	r.OnUnpack();
	r.OnUnpack();
	r.FlushAll(FLUSH_EXECUTE);
	r.OnUnpack();
	r.EndTransfer();

	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_EXECUTE], 1u);
	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_transfer.hist[1], 1u);
	EXPECT_EQ(r.c.per_transfer.hist[0], 1u);
}

TEST(MTVUTransferStatsTest, FlushWithNothingPendingCountsNothing)
{
	Recorder r;

	for (u32 i = 0; i < REASON_COUNT; ++i)
		r.FlushAll(static_cast<Reason>(i));

	for (u32 i = 0; i < REASON_COUNT; ++i)
	{
		EXPECT_EQ(r.c.per_transfer.flushes[i], 0u);
		EXPECT_EQ(r.c.per_dma.flushes[i], 0u);
	}
	for (u32 i = 0; i < kHistBuckets; ++i)
	{
		EXPECT_EQ(r.c.per_transfer.hist[i], 0u);
		EXPECT_EQ(r.c.per_dma.hist[i], 0u);
	}
}

TEST(MTVUTransferStatsTest, DmaScopeSpansTransfers)
{
	Recorder r;

	r.BeginDma();
	r.BeginTransfer();
	r.OnUnpack();
	r.EndTransfer();

	r.BeginTransfer();
	r.OnUnpack();
	r.EndTransfer();
	r.EndDma();

	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 2u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_dma.hist[1], 1u);
}

TEST(MTVUTransferStatsTest, NestedDmaScopeFlushesAtTheOutermostEnd)
{
	Recorder r;

	r.BeginDma();
	r.BeginTransfer();
	r.OnUnpack();
	r.EndTransfer();

	r.BeginDma();
	r.BeginTransfer();
	r.OnUnpack();
	r.EndTransfer();
	r.EndDma();

	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_BATCH_END], 0u);
	EXPECT_EQ(r.c.per_dma.pending, 2u);

	r.EndDma();

	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_dma.hist[1], 1u);
	EXPECT_EQ(r.c.per_dma.pending, 0u);
}

TEST(MTVUTransferStatsTest, TransferOutsideDmaScopeFlushesBoth)
{
	Recorder r;

	r.BeginTransfer();
	r.OnUnpack();
	r.EndTransfer();

	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_transfer.pending, 0u);
	EXPECT_EQ(r.c.per_dma.pending, 0u);
}

TEST(MTVUTransferStatsTest, WaitVUCountsPendingAndFlushes)
{
	Recorder r;

	r.BeginTransfer();
	r.OnUnpack();
	r.OnWaitVU();
	r.OnWaitVU();
	r.EndTransfer();

	EXPECT_EQ(r.c.wait_vu_calls, 2u);
	EXPECT_EQ(r.c.wait_vu_pending, 1u);
	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_WAIT_VU], 1u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_WAIT_VU], 1u);
	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 0u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_BATCH_END], 0u);
}

TEST(MTVUTransferStatsTest, UnpackOutsideTransferIsCounted)
{
	Recorder r;

	r.OnUnpack();
	r.BeginTransfer();
	r.OnUnpack();
	r.EndTransfer();

	EXPECT_EQ(r.c.unpacks, 2u);
	EXPECT_EQ(r.c.unpacks_outside_transfer, 1u);
}

TEST(MTVUTransferStatsTest, HistogramSumsToFlushesAndUnpacks)
{
	Recorder r;

	r.BeginDma();
	r.SetCaller(CALLER_MFIFO_RING);
	r.BeginTransfer();
	for (int i = 0; i < 3; ++i)
		r.OnUnpack();
	r.FlushAll(FLUSH_RING_WAIT);
	for (int i = 0; i < 5; ++i)
		r.OnUnpack();
	r.EndTransfer();

	r.SetCaller(CALLER_MFIFO_DIRECT);
	r.BeginTransfer();
	r.OnUnpack();
	r.FlushAll(FLUSH_KICK);
	r.OnUnpack();
	r.OnWaitVU();
	r.EndTransfer();
	r.EndDma();

	r.BeginTransfer();
	for (int i = 0; i < 10; ++i)
		r.OnUnpack();
	r.EndTransfer();

	auto check_shadow = [](const Shadow& s) {
		u64 flush_sum = 0;
		for (u32 i = 0; i < REASON_COUNT; ++i)
			flush_sum += s.flushes[i];

		u64 hist_sum = 0;
		for (u32 i = 0; i < kHistBuckets; ++i)
			hist_sum += s.hist[i];

		EXPECT_EQ(hist_sum, flush_sum);
		EXPECT_GT(flush_sum, 0u);
	};

	check_shadow(r.c.per_transfer);
	check_shadow(r.c.per_dma);
	EXPECT_EQ(r.c.unpacks, 20u);
}

TEST(MTVUTransferStatsTest, ReportWindowReportsEvery120Fields)
{
	ReportWindow w;
	u32 fields = 999;

	EXPECT_EQ(w.Tick(1000, fields), ReportWindow::REBASE);
	EXPECT_EQ(fields, 0u);
	EXPECT_EQ(w.Tick(1119, fields), ReportWindow::WAIT);
	EXPECT_EQ(fields, 0u);
	EXPECT_EQ(w.Tick(1120, fields), ReportWindow::REPORT);
	EXPECT_EQ(fields, 120u);
	EXPECT_EQ(w.Tick(1239, fields), ReportWindow::WAIT);
	EXPECT_EQ(fields, 0u);
	EXPECT_EQ(w.Tick(1240, fields), ReportWindow::REPORT);
	EXPECT_EQ(fields, 120u);
}

TEST(MTVUTransferStatsTest, ReportWindowLateTickReportsRealLength)
{
	ReportWindow w;
	u32 fields = 0;

	EXPECT_EQ(w.Tick(1000, fields), ReportWindow::REBASE);
	EXPECT_EQ(w.Tick(1125, fields), ReportWindow::REPORT);
	EXPECT_EQ(fields, 125u);
}

TEST(MTVUTransferStatsTest, ReportWindowRestartsOnBackwardAndLargeForwardJumps)
{
	ReportWindow w;
	u32 fields = 0;

	EXPECT_EQ(w.Tick(1000, fields), ReportWindow::REBASE);
	EXPECT_EQ(w.Tick(900, fields), ReportWindow::REBASE);
	EXPECT_EQ(w.Tick(1141, fields), ReportWindow::REBASE);
	EXPECT_EQ(w.Tick(1261, fields), ReportWindow::REPORT);
	EXPECT_EQ(fields, 120u);
}

TEST(MTVUTransferStatsTest, ReportWindowRestartsWhenALoadLandsInsideTheWindow)
{
	ReportWindow w;
	u32 fields = 0;

	EXPECT_EQ(w.Tick(1000, fields), ReportWindow::REBASE);
	EXPECT_EQ(w.Tick(1100, fields), ReportWindow::WAIT);
	w.Invalidate();
	EXPECT_EQ(w.Tick(1050, fields), ReportWindow::REBASE);
	EXPECT_EQ(w.Tick(1120, fields), ReportWindow::WAIT);
	EXPECT_EQ(w.Tick(1170, fields), ReportWindow::REPORT);
	EXPECT_EQ(fields, 120u);

	w.Invalidate();
	EXPECT_EQ(w.Tick(2000, fields), ReportWindow::REBASE);
	EXPECT_EQ(w.Tick(2050, fields), ReportWindow::WAIT);
	w.Invalidate();
	EXPECT_EQ(w.Tick(2110, fields), ReportWindow::REBASE);
	EXPECT_EQ(w.Tick(2120, fields), ReportWindow::WAIT);
	EXPECT_EQ(w.Tick(2230, fields), ReportWindow::REPORT);
	EXPECT_EQ(fields, 120u);
}

TEST(MTVUTransferStatsTest, UnpackOwnKickIsNotAFlushButAReserveKickIs)
{
	Recorder r;

	r.BeginTransfer();
	r.OnUnpack();
	r.FlushAll(FLUSH_KICK);
	r.OnUnpack();
	r.EndTransfer();

	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_KICK], 1u);
	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_transfer.hist[0], 2u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_KICK], 1u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_dma.hist[0], 2u);
	EXPECT_EQ(r.c.unpacks, 2u);
}

TEST(MTVUTransferStatsTest, ReserveKickFlushesAndOwnKicksDoNot)
{
	Recorder r;

	r.BeginTransfer();
	r.OnUnpack();
	r.OnKick();
	r.OnKick();
	r.OnUnpack();
	r.OnKick();
	r.EndTransfer();

	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_KICK], 1u);
	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_transfer.hist[0], 2u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_KICK], 1u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_dma.hist[0], 2u);
	EXPECT_EQ(r.c.unpacks, 2u);
}

TEST(MTVUTransferStatsTest, KickAfterAnExecuteFlushCountsOnce)
{
	Recorder r;

	r.BeginTransfer();
	r.OnUnpack();
	r.OnKick();
	r.FlushAll(FLUSH_EXECUTE);
	r.OnKick();
	r.EndTransfer();

	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_EXECUTE], 1u);
	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_KICK], 0u);
	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 0u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_EXECUTE], 1u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_KICK], 0u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_BATCH_END], 0u);
}

TEST(MTVUTransferStatsTest, OwnKicksAloneNeverFlush)
{
	Recorder r;

	r.BeginTransfer();
	for (int i = 0; i < 10; ++i)
	{
		r.OnUnpack();
		r.OnKick();
	}
	r.EndTransfer();

	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_KICK], 0u);
	EXPECT_EQ(r.c.per_transfer.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_transfer.hist[4], 1u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_KICK], 0u);
	EXPECT_EQ(r.c.per_dma.flushes[FLUSH_BATCH_END], 1u);
	EXPECT_EQ(r.c.per_dma.hist[4], 1u);
}
