// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

namespace MTVUTransferStats
{
	enum Caller : u32
	{
		CALLER_OTHER = 0,
		CALLER_FIFO,
		CALLER_DMA_CHAIN,
		CALLER_DMA_TAG,
		CALLER_MFIFO_RING,
		CALLER_MFIFO_DIRECT,
		CALLER_MFIFO_TAG,
		CALLER_COUNT
	};

	enum Reason : u32
	{
		FLUSH_BATCH_END = 0,
		FLUSH_EXECUTE,
		FLUSH_KICK,
		FLUSH_RING_WAIT,
		FLUSH_WAIT_VU,
		REASON_COUNT
	};

	constexpr u32 kHistBuckets = 6; // unpacks per flush: 1, 2, 3-4, 5-8, 9-16, 17 and more

	constexpr u32 HistBucket(u64 unpacks)
	{
		if (unpacks <= 1)
			return 0;
		if (unpacks == 2)
			return 1;
		if (unpacks <= 4)
			return 2;
		if (unpacks <= 8)
			return 3;
		if (unpacks <= 16)
			return 4;
		return 5;
	}

	// One batching scheme: how many unpacks wait for a notify, and what each flush found.
	struct Shadow
	{
		u64 pending = 0; // unpacks committed since the last flush; 0 means the flag is clear
		u64 flushes[REASON_COUNT] = {}; // flush points that found the flag set
		u64 hist[kHistBuckets] = {}; // unpacks per counted flush

		void OnUnpack() { ++pending; }

		bool Flush(Reason reason)
		{
			if (pending == 0)
				return false;
			++flushes[reason];
			++hist[HistBucket(pending)];
			pending = 0;
			return true;
		}
	};

	struct Counters
	{
		u64 transfers[CALLER_COUNT] = {}; // VIF1transfer calls by caller
		u64 transfers_with_unpack[CALLER_COUNT] = {}; // of those, calls that committed at least one unpack
		u64 unpacks = 0;
		u64 unpacks_outside_transfer = 0; // unpacks committed while no VIF1transfer call is running
		u64 wait_vu_calls = 0;
		u64 wait_vu_pending = 0; // WaitVU calls that found the per-transfer flag set
		Shadow per_transfer; // flushed at the end of each VIF1transfer call
		Shadow per_dma; // flushed at the end of the outermost DMA interrupt or FIFO write
	};

	// Runs on the EE thread only.
	class Recorder
	{
	public:
		Counters c;

		void SetCaller(Caller caller) { m_next_caller = caller; }

		void BeginTransfer()
		{
			m_active_caller = m_next_caller;
			m_next_caller = CALLER_OTHER;
			++c.transfers[m_active_caller];
			m_transfer_start_unpacks = c.unpacks;
			m_in_transfer = true;
		}

		void EndTransfer()
		{
			if (c.unpacks > m_transfer_start_unpacks)
				++c.transfers_with_unpack[m_active_caller];
			m_in_transfer = false;
			c.per_transfer.Flush(FLUSH_BATCH_END);
			if (m_dma_depth == 0)
				c.per_dma.Flush(FLUSH_BATCH_END);
		}

		void BeginDma() { ++m_dma_depth; }

		void EndDma()
		{
			if (m_dma_depth > 0)
				--m_dma_depth;
			if (m_dma_depth == 0)
				c.per_dma.Flush(FLUSH_BATCH_END);
		}

		void OnUnpack()
		{
			++c.unpacks;
			if (!m_in_transfer)
				++c.unpacks_outside_transfer;
			c.per_transfer.OnUnpack();
			c.per_dma.OnUnpack();
			// VifUnpack notifies right after it commits; that notify is the one being batched.
			m_own_kick_next = true;
		}

		// Every KickStart() call reports here. The unpack's own notify is not a flush point; any other one is.
		void OnKick()
		{
			if (m_own_kick_next)
			{
				m_own_kick_next = false;
				return;
			}
			FlushAll(FLUSH_KICK);
		}

		void FlushAll(Reason reason)
		{
			c.per_transfer.Flush(reason);
			c.per_dma.Flush(reason);
		}

		void OnWaitVU()
		{
			++c.wait_vu_calls;
			if (c.per_transfer.pending > 0)
				++c.wait_vu_pending;
			FlushAll(FLUSH_WAIT_VU);
		}

	private:
		Caller m_next_caller = CALLER_OTHER;
		Caller m_active_caller = CALLER_OTHER;
		u64 m_transfer_start_unpacks = 0;
		u32 m_dma_depth = 0;
		bool m_in_transfer = false;
		bool m_own_kick_next = false;
	};

	// Decides when a reporting window starts over and when it is complete.
	class ReportWindow
	{
	public:
		enum Action : u32
		{
			WAIT = 0, // window still open
			REBASE, // take a new baseline, print nothing
			REPORT, // window complete: print, then take a new baseline
		};

		static constexpr u32 kFields = 120;
		static constexpr u32 kMaxGap = 240;

		// The frame counter is restored by a save-state load, so the open window has no valid length.
		void Invalidate() { m_started = false; }

		// On REPORT, fields receives the window length.
		Action Tick(u32 frame, u32& fields)
		{
			fields = 0;
			if (!m_started || frame < m_last_frame || frame - m_last_frame > kMaxGap)
			{
				m_last_frame = frame;
				m_started = true;
				return REBASE;
			}
			if (frame - m_last_frame < kFields)
				return WAIT;
			fields = frame - m_last_frame;
			m_last_frame = frame;
			return REPORT;
		}

	private:
		u32 m_last_frame = 0;
		bool m_started = false;
	};
} // namespace MTVUTransferStats
