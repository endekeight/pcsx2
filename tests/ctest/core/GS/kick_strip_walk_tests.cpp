// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSVertexKickStripWalk.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace GSChunkedKick
{

	struct RecordedStripPlan
	{
		bool active = false;
		u64 accept[2] = {0, 0};
		u32 count = 0;
		u32 head0 = 0;
		u32 tail0 = 0;
		u32 next0 = 0;
		u32 itail0 = 0;
		u16* idx_buff = nullptr;
		bool convert_trailing = true;
		std::vector<u16> scratch_idx;
	};

	static RecordedStripPlan g_recorded_strip;

	inline PlannedChunk PlanTriangleStripForWalk(
		const u64 accept[2],
		u32 count,
		u32 head0,
		u32 tail0,
		u32 next0,
		u32 itail0,
		u16* RESTRICT idx_buff,
		bool convert_trailing = true)
	{
		const size_t needed_size = static_cast<size_t>(itail0) + 3u * kMaxChunkVertices + 16u;
		if (g_recorded_strip.scratch_idx.size() < needed_size)
			g_recorded_strip.scratch_idx.resize(needed_size, 0);

		const PlannedChunk plan = PlanTriangleStrip(
			accept, count, head0, tail0, next0, itail0, g_recorded_strip.scratch_idx.data(), convert_trailing);

		g_recorded_strip.active = true;
		g_recorded_strip.accept[0] = accept[0];
		g_recorded_strip.accept[1] = accept[1];
		g_recorded_strip.count = count;
		g_recorded_strip.head0 = head0;
		g_recorded_strip.tail0 = tail0;
		g_recorded_strip.next0 = next0;
		g_recorded_strip.itail0 = itail0;
		g_recorded_strip.idx_buff = idx_buff;
		g_recorded_strip.convert_trailing = convert_trailing;
		return plan;
	}

	inline void ConvertThroughWalk(
		const GIFPackedReg* RESTRICT r,
		u32 count,
		const PlannedChunk& plan,
		u32 uv,
		const GSVector4i& xyof,
		DepthLimitMode depth_limit,
		GSVertex* RESTRICT vtx_buff,
		GSVector4i xy_ring[4],
		u32& xy_tail,
		GSVertex& last_v,
		float& last_q)
	{
		if (!g_recorded_strip.active)
		{
			ConvertTriangleStripChunk(
				r, count, plan, uv, xyof, depth_limit,
				vtx_buff, xy_ring, xy_tail, last_v, last_q);
			return;
		}

		g_recorded_strip.active = false;
		const StripWalkResult walk = WalkTriangleStripChunk(
			r,
			g_recorded_strip.count,
			g_recorded_strip.accept,
			g_recorded_strip.convert_trailing,
			uv,
			xyof,
			depth_limit,
			g_recorded_strip.head0,
			g_recorded_strip.tail0,
			g_recorded_strip.next0,
			g_recorded_strip.itail0,
			vtx_buff,
			g_recorded_strip.idx_buff,
			xy_ring,
			xy_tail,
			last_v,
			last_q);

		EXPECT_EQ(walk.head, plan.head);
		EXPECT_EQ(walk.tail, plan.tail);
		EXPECT_EQ(walk.next, plan.next);
		EXPECT_EQ(walk.itail, plan.itail);
		EXPECT_EQ(walk.trailing_from, plan.trailing_from);
		EXPECT_EQ(walk.trailing_to, plan.trailing_to);
		EXPECT_EQ(walk.trailing_slot, plan.trailing_slot);
		EXPECT_EQ(walk.pre_copy_count, plan.pre_copy_count);
		if (count > 0)
			EXPECT_EQ(walk.pre_copy_dst, plan.pre_copy_dst);

		u32 plan_converted = 0;
		for (u32 j = 0; j < plan.job_count; ++j)
			plan_converted += static_cast<u32>(plan.jobs[j].to - plan.jobs[j].from);
		EXPECT_EQ(walk.converted, plan_converted);

		for (u32 k = g_recorded_strip.itail0; k < plan.itail; ++k)
			EXPECT_EQ(g_recorded_strip.idx_buff[k], g_recorded_strip.scratch_idx[k]) << "Index mismatch at " << k;
	}

} // namespace GSChunkedKick

#define PlanTriangleStrip PlanTriangleStripForWalk
#define ConvertTriangleStripChunk ConvertThroughWalk
#define GSKickChunkedTests GSKickChunkedWalkTests
#define GSKickChunkedListTests GSKickChunkedListWalkTests
#define GSKickChunkedSpriteTests GSKickChunkedSpriteWalkTests

#include "kick_chunked_tests.cpp"

#undef PlanTriangleStrip
#undef ConvertTriangleStripChunk
#undef GSKickChunkedTests
#undef GSKickChunkedListTests
#undef GSKickChunkedSpriteTests

namespace
{

	constexpr u32 kWalkTestMaxVertices = 1024;
	constexpr u32 kWalkTestMaxIndices = 4096;

	struct WalkTestState
	{
		GSVertex vtx[kWalkTestMaxVertices];
		u16 idx[kWalkTestMaxIndices];
		GSVector4i xy[4];
		u32 xy_tail = 0;
		u32 head = 0;
		u32 tail = 0;
		u32 next = 0;
		u32 itail = 0;
		GSVertex last_v;
		float last_q = 0.0f;
	};

	static void FillDistinctPackedVertices(GIFPackedReg* r, u32 count, std::mt19937& rng)
	{
		for (u32 i = 0; i < count; ++i)
		{
			r[3 * i + 0].U64[0] = static_cast<u64>(rng()) | (static_cast<u64>(rng()) << 32);
			const float q = (i % 7 == 0) ? 0.0f : (0.5f + static_cast<float>((rng() % 1000)) * 0.01f);
			r[3 * i + 0].STQ.Q = q;
			r[3 * i + 1].U64[0] = static_cast<u64>(rng()) | (static_cast<u64>(rng()) << 32);
			r[3 * i + 1].U64[1] = static_cast<u64>(rng()) | (static_cast<u64>(rng()) << 32);
			r[3 * i + 2].U64[0] = 0;
			r[3 * i + 2].U64[1] = 0;
			r[3 * i + 2].XYZF2.X = static_cast<u16>((100 + i * 13 + (rng() & 0xFF)) & 0xFFFF);
			r[3 * i + 2].XYZF2.Y = static_cast<u16>((200 + i * 17 + (rng() & 0xFF)) & 0xFFFF);
			r[3 * i + 2].XYZF2.Z = static_cast<u32>(rng());
			r[3 * i + 2].XYZF2.F = static_cast<u8>(rng() & 0xFF);
		}
	}

	static void InitSentinelState(WalkTestState& state, u32 head0, u32 tail0, u32 next0, u32 itail0, std::mt19937& rng)
	{
		std::memset(state.vtx, 0x5A, sizeof(state.vtx));
		std::memset(state.idx, 0xCD, sizeof(state.idx));
		for (u32 i = 0; i < tail0; ++i)
		{
			std::memset(&state.vtx[i], 0, sizeof(GSVertex));
			state.vtx[i].XYZ.X = static_cast<u16>(1000 + i);
			state.vtx[i].XYZ.Y = static_cast<u16>(2000 + i);
			state.vtx[i].XYZ.Z = 0x12340000u + i;
			state.vtx[i].RGBAQ.R = static_cast<u8>(i & 0xFF);
			state.vtx[i].RGBAQ.Q = 1.0f + static_cast<float>(i);
		}
		for (u32 k = 0; k < 4; ++k)
			state.xy[k] = GSVector4i(static_cast<int>(k * 10), static_cast<int>(k * 20), static_cast<int>(k * 10), static_cast<int>(k * 20));
		state.xy_tail = rng() & 0xFFu;
		state.head = head0;
		state.tail = tail0;
		state.next = next0;
		state.itail = itail0;
		std::memset(&state.last_v, 0x3C, sizeof(GSVertex));
		state.last_q = 0.25f;
	}

	static void BuildRandomAcceptMask(u64 accept[2], u32 count, u32 mode, std::mt19937& rng)
	{
		accept[0] = 0;
		accept[1] = 0;
		switch (mode)
		{
			case 0: // all accepted
				accept[0] = ~0ULL;
				accept[1] = ~0ULL;
				break;
			case 1: // none accepted
				accept[0] = 0;
				accept[1] = 0;
				break;
			case 2: // sparse
				for (u32 i = 0; i < 128; ++i)
				{
					if ((rng() % 10) == 0)
						accept[i >> 6] |= (1ULL << (i & 63));
				}
				break;
			case 3: // dense
				for (u32 i = 0; i < 128; ++i)
				{
					if ((rng() % 10) != 0)
						accept[i >> 6] |= (1ULL << (i & 63));
				}
				break;
			case 4: // runs of rejects 1..6 between accepts
			{
				u32 pos = rng() % 3;
				while (pos < 128)
				{
					accept[pos >> 6] |= (1ULL << (pos & 63));
					pos += 1u + (1u + (rng() % 6));
				}
				break;
			}
			default: // 50/50
				accept[0] = static_cast<u64>(rng()) | (static_cast<u64>(rng()) << 32);
				accept[1] = static_cast<u64>(rng()) | (static_cast<u64>(rng()) << 32);
				break;
		}

		// Inject random garbage bits at or above count.
		for (u32 i = count; i < 128; ++i)
		{
			if (rng() & 1)
				accept[i >> 6] |= (1ULL << (i & 63));
			else
				accept[i >> 6] &= ~(1ULL << (i & 63));
		}
	}

	static void CompareWalkVsReference(
		const WalkTestState& walk_state,
		const GSChunkedKick::StripWalkResult& walk_res,
		const WalkTestState& ref_state,
		const GSChunkedKick::PlannedChunk& ref_plan,
		u32 count,
		bool& matched,
		std::string& failure_msg)
	{
		matched = false;
		if (walk_res.head != ref_plan.head || walk_res.tail != ref_plan.tail ||
			walk_res.next != ref_plan.next || walk_res.itail != ref_plan.itail)
		{
			failure_msg = "State mismatch (head/tail/next/itail)";
			return;
		}
		if (walk_res.trailing_from != ref_plan.trailing_from ||
			walk_res.trailing_to != ref_plan.trailing_to ||
			walk_res.trailing_slot != ref_plan.trailing_slot)
		{
			failure_msg = "Trailing mismatch";
			return;
		}
		if (walk_res.pre_copy_count != ref_plan.pre_copy_count ||
			(count > 0 && walk_res.pre_copy_dst != ref_plan.pre_copy_dst))
		{
			failure_msg = "Pre-copy mismatch";
			return;
		}
		u32 ref_converted = 0;
		for (u32 j = 0; j < ref_plan.job_count; ++j)
			ref_converted += static_cast<u32>(ref_plan.jobs[j].to - ref_plan.jobs[j].from);
		if (walk_res.converted != ref_converted)
		{
			failure_msg = "Converted count mismatch";
			return;
		}
		if (std::memcmp(walk_state.vtx, ref_state.vtx, sizeof(walk_state.vtx)) != 0)
		{
			failure_msg = "Vertex buffer mismatch";
			return;
		}
		if (std::memcmp(walk_state.idx, ref_state.idx, sizeof(walk_state.idx)) != 0)
		{
			failure_msg = "Index buffer mismatch";
			return;
		}
		for (u32 k = 0; k < 4; ++k)
		{
			if (!walk_state.xy[k].eq(ref_state.xy[k]))
			{
				failure_msg = "xy_ring mismatch";
				return;
			}
		}
		if (walk_state.xy_tail != ref_state.xy_tail)
		{
			failure_msg = "xy_tail mismatch";
			return;
		}
		if (std::memcmp(&walk_state.last_v, &ref_state.last_v, sizeof(GSVertex)) != 0)
		{
			failure_msg = "last_v mismatch";
			return;
		}
		if (std::memcmp(&walk_state.last_q, &ref_state.last_q, sizeof(float)) != 0)
		{
			failure_msg = "last_q mismatch";
			return;
		}
		matched = true;
	}

} // namespace

TEST(GSKickStripWalkTests, RandomizedMatchesTwoPass)
{
	std::mt19937 rng(0xC1340002u);
	constexpr u32 kIterations = 120000;

	u32 compact_i0 = 0;
	u32 compact_i1 = 0;
	u32 compact_mid = 0;
	u32 no_compact = 0;

	GIFPackedReg regs[3 * GSChunkedKick::kMaxChunkVertices];
	const GSVector4i xyof(16 << 4, 32 << 4, 16 << 4, 32 << 4);

	for (u32 iter = 0; iter < kIterations; ++iter)
	{
		const u32 count = (rng() & 1) ? (1u + (rng() % 16u)) : (1u + (rng() % GSChunkedKick::kMaxChunkVertices));
		const u32 pending0 = rng() % 3u;
		const u32 head0 = 10u + (rng() % 32u);
		const u32 tail0 = head0 + pending0;
		const u32 next_kind = rng() % 3u;
		const u32 next0 = (next_kind == 0) ? (head0 - (1u + (rng() % 10u))) : (next_kind == 1 ? head0 : tail0);
		const u32 itail0 = rng() % 32u;
		const bool convert_trailing = (rng() & 1) != 0;
		const u32 uv = static_cast<u32>(rng());
		const GSChunkedKick::DepthLimitMode depth_limit = static_cast<GSChunkedKick::DepthLimitMode>(rng() % 3u);

		u64 accept[2];
		BuildRandomAcceptMask(accept, count, rng() % 6u, rng);
		FillDistinctPackedVertices(regs, count, rng);

		WalkTestState ref_state;
		InitSentinelState(ref_state, head0, tail0, next0, itail0, rng);
		WalkTestState walk_state = ref_state;

		const GSChunkedKick::PlannedChunk ref_plan = GSChunkedKick::PlanTriangleStrip(
			accept, count, ref_state.head, ref_state.tail, ref_state.next, ref_state.itail,
			ref_state.idx, convert_trailing);
		GSChunkedKick::ConvertTriangleStripChunk(
			regs, count, ref_plan, uv, xyof, depth_limit,
			ref_state.vtx, ref_state.xy, ref_state.xy_tail, ref_state.last_v, ref_state.last_q);

		const GSChunkedKick::StripWalkResult walk_res = GSChunkedKick::WalkTriangleStripChunk(
			regs, count, accept, convert_trailing, uv, xyof, depth_limit,
			walk_state.head, walk_state.tail, walk_state.next, walk_state.itail,
			walk_state.vtx, walk_state.idx, walk_state.xy, walk_state.xy_tail,
			walk_state.last_v, walk_state.last_q);

		bool matched = false;
		std::string failure_msg;
		CompareWalkVsReference(walk_state, walk_res, ref_state, ref_plan, count, matched, failure_msg);
		ASSERT_TRUE(matched)
			<< failure_msg
			<< " at iter=" << iter
			<< " count=" << count
			<< " pending0=" << pending0
			<< " head0=" << head0
			<< " tail0=" << tail0
			<< " next0=" << next0
			<< " itail0=" << itail0
			<< " convert_trailing=" << convert_trailing
			<< " depth_limit=" << static_cast<u32>(depth_limit)
			<< " accept0=0x" << std::hex << accept[0]
			<< " accept1=0x" << accept[1] << std::dec;

		// Track compaction categories for coverage verification.
		u64 w0 = accept[0] & (~0ULL << (2u - pending0));
		u64 w1 = accept[1];
		if (count <= 64u)
		{
			w0 &= (count == 64u) ? ~0ULL : ((1ULL << count) - 1ULL);
			w1 = 0;
		}
		else
		{
			w1 &= (count == 128u) ? ~0ULL : ((1ULL << (count - 64u)) - 1ULL);
		}
		bool saw_compaction = false;
		if (walk_res.pre_copy_count == 2u)
		{
			compact_i0++;
			saw_compaction = true;
		}
		else if (walk_res.pre_copy_count == 1u)
		{
			compact_i1++;
			saw_compaction = true;
		}

		// Check if any compaction occurred at i >= 2 (either initial next0 < head0 + first_i - 2, or gap >= 4).
		u32 prev_i = ~0u;
		bool saw_mid = false;
		for (u32 idx = 0; idx < count; ++idx)
		{
			const u64 word = (idx < 64u) ? w0 : w1;
			if ((word & (1ULL << (idx & 63u))) == 0)
				continue;
			if (prev_i == ~0u)
			{
				if (idx >= 2u && next0 < tail0 + idx - 2u)
					saw_mid = true;
			}
			else if (idx - prev_i >= 4u)
			{
				saw_mid = true;
			}
			prev_i = idx;
		}
		if (saw_mid)
		{
			compact_mid++;
			saw_compaction = true;
		}
		if (!saw_compaction)
			no_compact++;
	}

	EXPECT_GE(compact_i0, 1000u);
	EXPECT_GE(compact_i1, 1000u);
	EXPECT_GE(compact_mid, 1000u);
	EXPECT_GE(no_compact, 1000u);
}

TEST(GSKickStripWalkTests, MultiChunkSequenceMatchesTwoPass)
{
	std::mt19937 rng(0xC1340003u);
	constexpr u32 kPackets = 2000;
	const GSVector4i xyof(8 << 4, 12 << 4, 8 << 4, 12 << 4);
	GIFPackedReg regs[3 * 400];

	for (u32 pkt = 0; pkt < kPackets; ++pkt)
	{
		const u32 total = 1u + (rng() % 400u);
		FillDistinctPackedVertices(regs, total, rng);

		WalkTestState ref_state;
		InitSentinelState(ref_state, 0, 0, 0, 0, rng);
		WalkTestState walk_state = ref_state;

		const u32 uv = static_cast<u32>(rng());
		const GSChunkedKick::DepthLimitMode depth_limit = static_cast<GSChunkedKick::DepthLimitMode>(rng() % 3u);

		u32 offset = 0;
		u32 chunk_idx = 0;
		while (offset < total)
		{
			const u32 remaining = total - offset;
			const u32 chunk_req = 6u + (rng() % (GSChunkedKick::kMaxChunkVertices - 5u));
			const u32 count = std::min<u32>(remaining, chunk_req);
			const bool is_last = (offset + count == total);

			u64 accept[2];
			BuildRandomAcceptMask(accept, count, rng() % 6u, rng);

			const GSChunkedKick::PlannedChunk ref_plan = GSChunkedKick::PlanTriangleStrip(
				accept, count, ref_state.head, ref_state.tail, ref_state.next, ref_state.itail,
				ref_state.idx, is_last);
			GSChunkedKick::ConvertTriangleStripChunk(
				regs + 3u * offset, count, ref_plan, uv, xyof, depth_limit,
				ref_state.vtx, ref_state.xy, ref_state.xy_tail, ref_state.last_v, ref_state.last_q);
			ref_state.head = ref_plan.head;
			ref_state.tail = ref_plan.tail;
			ref_state.next = ref_plan.next;
			ref_state.itail = ref_plan.itail;

			const GSChunkedKick::StripWalkResult walk_res = GSChunkedKick::WalkTriangleStripChunk(
				regs + 3u * offset, count, accept, is_last, uv, xyof, depth_limit,
				walk_state.head, walk_state.tail, walk_state.next, walk_state.itail,
				walk_state.vtx, walk_state.idx, walk_state.xy, walk_state.xy_tail,
				walk_state.last_v, walk_state.last_q);
			walk_state.head = walk_res.head;
			walk_state.tail = walk_res.tail;
			walk_state.next = walk_res.next;
			walk_state.itail = walk_res.itail;

			bool matched = false;
			std::string failure_msg;
			CompareWalkVsReference(walk_state, walk_res, ref_state, ref_plan, count, matched, failure_msg);
			ASSERT_TRUE(matched)
				<< failure_msg
				<< " at pkt=" << pkt
				<< " chunk=" << chunk_idx
				<< " offset=" << offset
				<< " count=" << count
				<< " is_last=" << is_last;

			offset += count;
			chunk_idx++;
		}
	}
}

TEST(GSKickStripWalkTests, ExactHeapAllocationEndNoOverread)
{
	const u32 counts[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 126, 127, 128};
	const GSVector4i xyof(16 << 4, 16 << 4, 16 << 4, 16 << 4);
	std::mt19937 rng(0xC1340004u);

	for (const u32 count : counts)
	{
		auto regs = std::make_unique<GIFPackedReg[]>(3u * count);
		FillDistinctPackedVertices(regs.get(), count, rng);

		const u64 masks[3][2] = {
			{~0ULL, ~0ULL},
			{0ULL, 0ULL},
			{0xAAAAAAAAAAAAAAAAULL, 0xAAAAAAAAAAAAAAAAULL},
		};

		for (u32 m = 0; m < 3; ++m)
		{
			WalkTestState ref_state;
			InitSentinelState(ref_state, 0, 0, 0, 0, rng);
			WalkTestState walk_state = ref_state;

			const GSChunkedKick::PlannedChunk ref_plan = GSChunkedKick::PlanTriangleStrip(
				masks[m], count, ref_state.head, ref_state.tail, ref_state.next, ref_state.itail,
				ref_state.idx, true);
			GSChunkedKick::ConvertTriangleStripChunk(
				regs.get(), count, ref_plan, 0u, xyof, GSChunkedKick::DepthLimitMode::Disabled,
				ref_state.vtx, ref_state.xy, ref_state.xy_tail, ref_state.last_v, ref_state.last_q);

			const GSChunkedKick::StripWalkResult walk_res = GSChunkedKick::WalkTriangleStripChunk(
				regs.get(), count, masks[m], true, 0u, xyof, GSChunkedKick::DepthLimitMode::Disabled,
				walk_state.head, walk_state.tail, walk_state.next, walk_state.itail,
				walk_state.vtx, walk_state.idx, walk_state.xy, walk_state.xy_tail,
				walk_state.last_v, walk_state.last_q);

			bool matched = false;
			std::string failure_msg;
			CompareWalkVsReference(walk_state, walk_res, ref_state, ref_plan, count, matched, failure_msg);
			ASSERT_TRUE(matched)
				<< failure_msg
				<< " at count=" << count
				<< " mask=" << m;
		}
	}
}
