// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <cstddef>
#include <cstdio>

enum class GSTCSourceBranch : u8
{
	RtOffset,
	Rt,
	Plain,
};

inline const char* GSTCSourceBranchName(GSTCSourceBranch branch)
{
	switch (branch)
	{
		case GSTCSourceBranch::RtOffset:
			return "rt_offset";
		case GSTCSourceBranch::Rt:
			return "rt";
		case GSTCSourceBranch::Plain:
			return "plain";
	}
	return "unknown";
}

enum class GSTCHashReason : u8
{
	NotCalled,
	Hit,
	Inserted,
	Replacement,
	EarlyNoCache,
	LateNoCache,
	OutOfMemory,
};

inline const char* GSTCHashReasonName(GSTCHashReason reason)
{
	switch (reason)
	{
		case GSTCHashReason::NotCalled:
			return "not_called";
		case GSTCHashReason::Hit:
			return "hit";
		case GSTCHashReason::Inserted:
			return "inserted";
		case GSTCHashReason::Replacement:
			return "replacement";
		case GSTCHashReason::EarlyNoCache:
			return "early_no_cache";
		case GSTCHashReason::LateNoCache:
			return "late_no_cache";
		case GSTCHashReason::OutOfMemory:
			return "out_of_memory";
	}
	return "unknown";
}

enum class GSTCCacheRule : u8
{
	None,
	Preload,
	Cache,
};

inline const char* GSTCCacheRuleName(GSTCCacheRule rule)
{
	switch (rule)
	{
		case GSTCCacheRule::None:
			return "none";
		case GSTCCacheRule::Preload:
			return "preload";
		case GSTCCacheRule::Cache:
			return "cache";
	}
	return "unknown";
}

constexpr u32 GSTC_SOURCE_ORIGIN_MIN_BYTES = 1048576;

constexpr bool GSTCSourceOriginTracked(u64 bytes)
{
	return bytes >= GSTC_SOURCE_ORIGIN_MIN_BYTES;
}

struct GSTCSourceOriginRecord
{
	u32 seq = 0;
	u32 gl = 0;
	u32 tbp = 0;
	u32 tbw = 0;
	u32 psm = 0;
	u32 tw = 0;
	u32 th = 0;
	u32 wms = 0;
	u32 wmt = 0;
	int region_minx = 0;
	int region_maxx = 0;
	int region_miny = 0;
	int region_maxy = 0;
	int width = 0;
	int height = 0;
	u64 bytes = 0;
	u32 fmt = 0;
	u32 paltex = 0;
	u32 pal = 0;
	GSTCSourceBranch branch = GSTCSourceBranch::Plain;
	GSTCHashReason hc = GSTCHashReason::NotCalled;
	GSTCCacheRule cache_rule = GSTCCacheRule::None;
	u32 preload = 0;
	u32 force_temp = 0;
	u64 inval_pages = 0;
	u64 upload_blocks = 0;
	u64 updates = 0;
	u32 removed = 0;
};

inline int GSTCSourceOriginFormat(char* buf, size_t size, const GSTCSourceOriginRecord& r)
{
	return std::snprintf(
		buf,
		size,
		"GSTCSRCORIGIN: seq=%u gl=%u tbp=0x%x tbw=%u psm=0x%x tw=%u th=%u wms=%u wmt=%u region=%d,%d,%d,%d size=%dx%d bytes=%llu fmt=%u paltex=%u pal=%u branch=%s hc=%s cache_rule=%s preload=%u force_temp=%u inval_pages=%llu upload_blocks=%llu updates=%llu removed=%u",
		r.seq,
		r.gl,
		r.tbp,
		r.tbw,
		r.psm,
		r.tw,
		r.th,
		r.wms,
		r.wmt,
		r.region_minx,
		r.region_maxx,
		r.region_miny,
		r.region_maxy,
		r.width,
		r.height,
		static_cast<unsigned long long>(r.bytes),
		r.fmt,
		r.paltex,
		r.pal,
		GSTCSourceBranchName(r.branch),
		GSTCHashReasonName(r.hc),
		GSTCCacheRuleName(r.cache_rule),
		r.preload,
		r.force_temp,
		static_cast<unsigned long long>(r.inval_pages),
		static_cast<unsigned long long>(r.upload_blocks),
		static_cast<unsigned long long>(r.updates),
		r.removed);
}

inline int GSTCSourceOriginFormatWindow(
	char* buf,
	size_t size,
	u32 presents,
	u32 tracked,
	u64 created_ge1m,
	u64 created_temp_ge1m,
	u64 untracked_blocks,
	u64 untracked_ge1m_blocks,
	u32 preload)
{
	return std::snprintf(
		buf,
		size,
		"GSTCSRCORIGIN: window presents=%u tracked=%u created_ge1m=%llu created_temp_ge1m=%llu untracked_blocks=%llu untracked_ge1m_blocks=%llu preload=%u",
		presents,
		tracked,
		static_cast<unsigned long long>(created_ge1m),
		static_cast<unsigned long long>(created_temp_ge1m),
		static_cast<unsigned long long>(untracked_blocks),
		static_cast<unsigned long long>(untracked_ge1m_blocks),
		preload);
}
