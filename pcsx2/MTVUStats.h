// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// C78 Stage 0 measurement switch: counts the EE thread's VIF1 unpack hand-offs to the threaded VU1.
// Leave at 0; it is a measurement build switch only.
#ifndef MTVU_UNPACK_STATS
#define MTVU_UNPACK_STATS 0
#endif

#include "common/Pcsx2Types.h"

namespace MTVUStats
{
	constexpr u32 kSizeBuckets = 16;

	// Bucket i covers [64*i, 64*i+63] bytes; the last bucket covers 960 bytes and above.
	constexpr u32 SizeBucket(u32 bytes)
	{
		return bytes / 64 >= kSizeBuckets - 1 ? kSizeBuckets - 1 : bytes / 64;
	}

	enum class NotifyState : u32
	{
		Dead = 0,
		Spinning,
		Sleeping,
		Running0,
		RunningN,
		Count
	};

	// Maps the pre-notify WorkSema::m_state value (see state enum in common/Threading.h) to NotifyState.
	// STATE_FLAG_WAITING_EMPTY (1 << 30) may be OR-ed onto any running state.
	constexpr NotifyState ClassifyOldState(s32 old)
	{
		const s32 s = (old >= 0) ? (old & ((1 << 30) - 1)) : old;
		if (s < -2)
			return NotifyState::Dead;
		if (s == -2)
			return NotifyState::Spinning;
		if (s == -1)
			return NotifyState::Sleeping;
		if (s == 0)
			return NotifyState::Running0;
		return NotifyState::RunningN;
	}

	enum Slot : u32
	{
		UNPACKS = 0,
		UNPACK_BYTES,
		NOTIFY_DEAD,
		NOTIFY_SPINNING,
		NOTIFY_SLEEPING,
		NOTIFY_RUNNING0,
		NOTIFY_RUNNINGN,
		UNPACK_NOTIFY_DEAD,
		UNPACK_NOTIFY_SPINNING,
		UNPACK_NOTIFY_SLEEPING,
		UNPACK_NOTIFY_RUNNING0,
		UNPACK_NOTIFY_RUNNINGN,
		RESERVE_CALLS,
		RESERVE_WAITS,
		WAIT_YIELDS,
		RING_WRAPS,
		SLOT_COUNT
	};
} // namespace MTVUStats

#if MTVU_UNPACK_STATS
extern u64 g_mtvu_stats[MTVUStats::SLOT_COUNT];
extern u64 g_mtvu_size_hist[MTVUStats::kSizeBuckets];
void MTVUStatsTick();
#endif
