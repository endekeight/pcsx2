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

enum class GSTCRemoveSite : u8
{
	None,
	LookupRtExtent,
	InvalRtDraw,
	InvalRtHalf,
	InvalHashOrNoPartial,
	InvalRtInput,
	TargetRemoved,
	Aged,
	RemoveAll,
	Unknown,
	Count,
};

inline const char* GSTCRemoveSiteName(GSTCRemoveSite site)
{
	switch (site)
	{
		case GSTCRemoveSite::None:
			return "none";
		case GSTCRemoveSite::LookupRtExtent:
			return "lookup_rt_extent";
		case GSTCRemoveSite::InvalRtDraw:
			return "inval_rt_draw";
		case GSTCRemoveSite::InvalRtHalf:
			return "inval_rt_half";
		case GSTCRemoveSite::InvalHashOrNoPartial:
			return "inval_hash_or_nopartial";
		case GSTCRemoveSite::InvalRtInput:
			return "inval_rt_input";
		case GSTCRemoveSite::TargetRemoved:
			return "target_removed";
		case GSTCRemoveSite::Aged:
			return "aged";
		case GSTCRemoveSite::RemoveAll:
			return "remove_all";
		case GSTCRemoveSite::Unknown:
			return "unknown";
		default:
			return "unknown";
	}
}

enum class GSTCMaskVerdict : u8
{
	Preserved,
	Written,
	NotApplicable,
};

inline const char* GSTCMaskVerdictName(GSTCMaskVerdict verdict)
{
	switch (verdict)
	{
		case GSTCMaskVerdict::Preserved:
			return "preserved";
		case GSTCMaskVerdict::Written:
			return "written";
		case GSTCMaskVerdict::NotApplicable:
			return "not_applicable";
	}
	return "not_applicable";
}

constexpr GSTCMaskVerdict GSTCDrawMaskVerdict(u32 draw_psm, u32 mask, u32 src_psm)
{
	u32 draw_bits = 0;
	if (draw_psm == 0x00 || draw_psm == 0x30)
		draw_bits = 0xFFFFFFFFu;
	else if (draw_psm == 0x01 || draw_psm == 0x31)
		draw_bits = 0x00FFFFFFu;
	else
		return GSTCMaskVerdict::NotApplicable;

	u32 source_bits = 0;
	if (src_psm == 0x1B)
		source_bits = 0xFF000000u;
	else if (src_psm == 0x24)
		source_bits = 0x0F000000u;
	else if (src_psm == 0x2C)
		source_bits = 0xF0000000u;
	else
		return GSTCMaskVerdict::NotApplicable;

	const u32 written = draw_bits & ~mask;
	return (written & source_bits) == 0 ? GSTCMaskVerdict::Preserved : GSTCMaskVerdict::Written;
}

enum class GSTCOverlapVerdict : u8
{
	ReadOverlap,
	ExtentOnly,
	NoRead,
};

inline const char* GSTCOverlapVerdictName(GSTCOverlapVerdict verdict)
{
	switch (verdict)
	{
		case GSTCOverlapVerdict::ReadOverlap:
			return "read_overlap";
		case GSTCOverlapVerdict::ExtentOnly:
			return "extent_only";
		case GSTCOverlapVerdict::NoRead:
			return "no_read";
	}
	return "no_read";
}

// Both [draw_start, draw_end] and [read_start, read_end] are inclusive end-block ranges.
constexpr GSTCOverlapVerdict GSTCReadOverlapVerdict(u32 draw_start, u32 draw_end, bool has_read, u32 read_start, u32 read_end)
{
	if (!has_read)
		return GSTCOverlapVerdict::NoRead;
	if (draw_end >= read_start && draw_start <= read_end)
		return GSTCOverlapVerdict::ReadOverlap;
	return GSTCOverlapVerdict::ExtentOnly;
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
	GSTCRemoveSite remove_site = GSTCRemoveSite::None;
};

inline int GSTCSourceOriginFormat(char* buf, size_t size, const GSTCSourceOriginRecord& r)
{
	return std::snprintf(
		buf,
		size,
		"GSTCSRCORIGIN: seq=%u gl=%u tbp=0x%x tbw=%u psm=0x%x tw=%u th=%u wms=%u wmt=%u region=%d,%d,%d,%d size=%dx%d bytes=%llu fmt=%u paltex=%u pal=%u branch=%s hc=%s cache_rule=%s preload=%u force_temp=%u inval_pages=%llu upload_blocks=%llu updates=%llu removed=%u site=%s",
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
		r.removed,
		GSTCRemoveSiteName(r.remove_site));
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

inline int GSTCSourceOriginFormatRemovals(char* buf, size_t size, const char* label, const u64* counts)
{
	return std::snprintf(
		buf,
		size,
		"GSTCSRCORIGIN: %s lookup_rt_extent=%llu inval_rt_draw=%llu inval_rt_half=%llu inval_hash_or_nopartial=%llu inval_rt_input=%llu target_removed=%llu aged=%llu remove_all=%llu unknown=%llu",
		label,
		static_cast<unsigned long long>(counts[static_cast<size_t>(GSTCRemoveSite::LookupRtExtent)]),
		static_cast<unsigned long long>(counts[static_cast<size_t>(GSTCRemoveSite::InvalRtDraw)]),
		static_cast<unsigned long long>(counts[static_cast<size_t>(GSTCRemoveSite::InvalRtHalf)]),
		static_cast<unsigned long long>(counts[static_cast<size_t>(GSTCRemoveSite::InvalHashOrNoPartial)]),
		static_cast<unsigned long long>(counts[static_cast<size_t>(GSTCRemoveSite::InvalRtInput)]),
		static_cast<unsigned long long>(counts[static_cast<size_t>(GSTCRemoveSite::TargetRemoved)]),
		static_cast<unsigned long long>(counts[static_cast<size_t>(GSTCRemoveSite::Aged)]),
		static_cast<unsigned long long>(counts[static_cast<size_t>(GSTCRemoveSite::RemoveAll)]),
		static_cast<unsigned long long>(counts[static_cast<size_t>(GSTCRemoveSite::Unknown)]));
}

inline int GSTCSourceOriginFormatRtDraw(char* buf, size_t size, const u64* kind3, const u64* verdict3)
{
	return std::snprintf(
		buf,
		size,
		"GSTCSRCORIGIN: rtdraw_pal other=%llu frame=%llu depth=%llu preserved=%llu written=%llu not_applicable=%llu",
		static_cast<unsigned long long>(kind3[0]),
		static_cast<unsigned long long>(kind3[1]),
		static_cast<unsigned long long>(kind3[2]),
		static_cast<unsigned long long>(verdict3[static_cast<size_t>(GSTCMaskVerdict::Preserved)]),
		static_cast<unsigned long long>(verdict3[static_cast<size_t>(GSTCMaskVerdict::Written)]),
		static_cast<unsigned long long>(verdict3[static_cast<size_t>(GSTCMaskVerdict::NotApplicable)]));
}

inline int GSTCSourceOriginFormatRtDrawKey(char* buf, size_t size, bool depth, u32 psm, u32 mask, u64 count)
{
	return std::snprintf(
		buf,
		size,
		"GSTCSRCORIGIN: rtdraw_key kind=%s psm=0x%x mask=0x%08x count=%llu",
		depth ? "depth" : "frame",
		psm,
		mask,
		static_cast<unsigned long long>(count));
}

inline int GSTCSourceOriginFormatOverlap(char* buf, size_t size, const u64* verdict3)
{
	return std::snprintf(
		buf,
		size,
		"GSTCSRCORIGIN: rtdraw_overlap read_overlap=%llu extent_only=%llu no_read=%llu",
		static_cast<unsigned long long>(verdict3[static_cast<size_t>(GSTCOverlapVerdict::ReadOverlap)]),
		static_cast<unsigned long long>(verdict3[static_cast<size_t>(GSTCOverlapVerdict::ExtentOnly)]),
		static_cast<unsigned long long>(verdict3[static_cast<size_t>(GSTCOverlapVerdict::NoRead)]));
}

inline int GSTCSourceOriginFormatOverlapKey(
	char* buf,
	size_t size,
	u32 draw_start,
	u32 draw_end,
	u32 src_tbp,
	u32 src_end,
	u32 read_start,
	u32 read_end,
	const char* verdict,
	u64 count)
{
	return std::snprintf(
		buf,
		size,
		"GSTCSRCORIGIN: rtdraw_range draw=0x%x-0x%x src=0x%x-0x%x read=0x%x-0x%x verdict=%s count=%llu",
		draw_start,
		draw_end,
		src_tbp,
		src_end,
		read_start,
		read_end,
		verdict,
		static_cast<unsigned long long>(count));
}
