// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSVertexKickChunked.h"
#include "GS/GSVertexKickStripDecide.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <random>
#include <vector>

#if defined(ARCH_ARM64)

namespace GSChunkedKick
{

	inline DecidedChunk DecideTriangleStripThroughVector(
		const VertexInput* RESTRICT verts,
		u32 count,
		const GSVector4i* carried_xy,
		u32 carried_count,
		const GSVector4i& xyof,
		const GSVector4i& scissor_cull,
		bool scissor_invalid,
		bool nativeres,
		bool aa1_expand = false)
	{
		const u32 n = std::min<u32>(count, kMaxChunkVertices);
		std::vector<GIFPackedReg> pkt(3u * n);
		for (u32 i = 0; i < n; ++i)
		{
			pkt[3u * i + 0u].U64[0] = 0xFFFFFFFFFFFFFFFFull;
			pkt[3u * i + 0u].U64[1] = 0xFFFFFFFFFFFFFFFFull;
			pkt[3u * i + 1u].U64[0] = 0xFFFFFFFFFFFFFFFFull;
			pkt[3u * i + 1u].U64[1] = 0xFFFFFFFFFFFFFFFFull;
			pkt[3u * i + 2u].U32[0] = static_cast<u32>(verts[i].x) | 0xFFFF0000u;
			pkt[3u * i + 2u].U32[1] = static_cast<u32>(verts[i].y) | 0xFFFF0000u;
			pkt[3u * i + 2u].U32[2] = 0xFFFFFFFFu;
			pkt[3u * i + 2u].U32[3] = 0xFFFF7FFFu | ((verts[i].skip != 0u) ? 0x8000u : 0u);
		}
		return DecideTriangleStripPackedVector(
			pkt.data(), count, carried_xy, carried_count, xyof, scissor_cull, scissor_invalid, nativeres, aa1_expand);
	}

} // namespace GSChunkedKick

#define DecideTriangleStrip DecideTriangleStripThroughVector
#define DecideTriangleStripPacked DecideTriangleStripPackedVector
#define GSKickChunkedTests GSKickChunkedVectorDecideTests
#define GSKickChunkedListTests GSKickChunkedListVectorDecideTests
#define GSKickChunkedSpriteTests GSKickChunkedSpriteVectorDecideTests
#include "kick_chunked_tests.cpp"
#undef DecideTriangleStrip
#undef DecideTriangleStripPacked
#undef GSKickChunkedTests
#undef GSKickChunkedListTests
#undef GSKickChunkedSpriteTests

TEST(GSKickStripDecideTests, RandomizedMatchesScalar)
{
	constexpr u32 kSeed = 0xC134D3C1u;
	constexpr u32 kIterations = 200000u;
	std::mt19937 rng(kSeed);

	u64 total_accepted = 0;
	u64 total_rejected = 0;

	std::vector<GIFPackedReg> pkt(3u * GSChunkedKick::kMaxChunkVertices);

	for (u32 iter = 0; iter < kIterations; ++iter)
	{
		const u32 count_mode = rng() % 10u;
		const u32 count = (count_mode < 5u) ? (1u + (rng() % 16u)) : (1u + (rng() % GSChunkedKick::kMaxChunkVertices));
		const u32 carried_count = rng() % 3u;
		const bool nativeres = (rng() & 1u) != 0u;
		const bool scissor_invalid = (rng() % 20u) == 0u;

		int off_x = 0;
		int off_y = 0;
		const u32 off_mode = rng() % 4u;
		if (off_mode == 1u)
		{
			off_x = 65535;
			off_y = 65535;
		}
		else if (off_mode >= 2u)
		{
			off_x = static_cast<int>(rng() % 65536u);
			off_y = static_cast<int>(rng() % 65536u);
		}
		const GSVector4i xyof(off_x, off_y, off_x, off_y);

		int cull_x0 = 0;
		int cull_y0 = 0;
		int cull_x1 = 0;
		int cull_y1 = 0;
		const u32 cull_mode = rng() % 8u;
		if (cull_mode == 0u)
		{
			// Negative left/top edge
			cull_x0 = -8 - static_cast<int>(rng() % 32u);
			cull_y0 = -8 - static_cast<int>(rng() % 32u);
			cull_x1 = cull_x0 + 16 + static_cast<int>(rng() % 4096u);
			cull_y1 = cull_y0 + 16 + static_cast<int>(rng() % 4096u);
		}
		else if (cull_mode == 1u)
		{
			// One-pixel wide or tall
			cull_x0 = static_cast<int>(rng() % 4096u) - 2048;
			cull_y0 = static_cast<int>(rng() % 4096u) - 2048;
			cull_x1 = cull_x0 + 16;
			cull_y1 = cull_y0 + 16;
		}
		else if (cull_mode == 2u)
		{
			// Empty
			cull_x0 = static_cast<int>(rng() % 1024u);
			cull_y0 = static_cast<int>(rng() % 1024u);
			cull_x1 = cull_x0;
			cull_y1 = cull_y0;
		}
		else if (cull_mode == 3u)
		{
			// Inverted
			cull_x0 = 500;
			cull_y0 = 500;
			cull_x1 = 400;
			cull_y1 = 400;
		}
		else
		{
			cull_x0 = static_cast<int>(rng() % 16384u) - 4096;
			cull_y0 = static_cast<int>(rng() % 16384u) - 4096;
			cull_x1 = cull_x0 + 1 + static_cast<int>(rng() % 16384u);
			cull_y1 = cull_y0 + 1 + static_cast<int>(rng() % 16384u);
		}
		const GSVector4i scissor_cull(cull_x0, cull_y0, cull_x1, cull_y1);

		const auto pick_coord = [&](int off, int edge0, int edge1) -> u16 {
			const u32 m = rng() % 16u;
			if (m == 0u)
				return 0u;
			if (m == 1u)
				return 65535u;
			if (m <= 3u)
			{
				const int base = (m == 2u) ? edge0 : edge1;
				const int delta = static_cast<int>(rng() % 37u) - 18;
				const int raw = base + off + delta;
				return static_cast<u16>(std::clamp(raw, 0, 65535));
			}
			if (m <= 5u)
			{
				const int mult = static_cast<int>(rng() % 4096u) * 16;
				const int delta = static_cast<int>(rng() % 5u) - 2;
				return static_cast<u16>(std::clamp(mult + delta, 0, 65535));
			}
			const int span = std::max(1, edge1 - edge0 + 64);
			const int raw = edge0 + off - 32 + static_cast<int>(rng() % static_cast<u32>(span));
			return static_cast<u16>(std::clamp(raw, 0, 65535));
		};

		std::array<GSVector4i, 2> carried_xy;
		for (u32 c = 0; c < carried_count; ++c)
		{
			const int cx = static_cast<int>(pick_coord(off_x, cull_x0, cull_x1)) - off_x;
			const int cy = static_cast<int>(pick_coord(off_y, cull_y0, cull_y1)) - off_y;
			carried_xy[c] = GSVector4i(cx, cy, cx, cy);
		}

		for (u32 i = 0; i < count; ++i)
		{
			u16 vx = 0;
			u16 vy = 0;
			if (i > 0u && (rng() % 4u) == 0u)
			{
				const u32 back = 1u + (rng() % std::min<u32>(i, 3u));
				vx = static_cast<u16>(pkt[3u * (i - back) + 2u].U32[0] & 0xFFFFu);
				vy = static_cast<u16>(pkt[3u * (i - back) + 2u].U32[1] & 0xFFFFu);
			}
			else
			{
				vx = pick_coord(off_x, cull_x0, cull_x1);
				vy = pick_coord(off_y, cull_y0, cull_y1);
			}

			const bool skip = (rng() % 7u) == 0u;
			pkt[3u * i + 2u].U32[0] = static_cast<u32>(vx) | (rng() & 0xFFFF0000u);
			pkt[3u * i + 2u].U32[1] = static_cast<u32>(vy) | (rng() & 0xFFFF0000u);
			pkt[3u * i + 2u].U32[2] = rng();
			pkt[3u * i + 2u].U32[3] = (rng() & ~0x8000u) | (skip ? 0x8000u : 0u);
		}

		const GSChunkedKick::DecidedChunk expected = GSChunkedKick::DecideTriangleStripPacked(
			pkt.data(), count, carried_xy.data(), carried_count, xyof, scissor_cull, scissor_invalid, nativeres, false);
		const GSChunkedKick::DecidedChunk actual = GSChunkedKick::DecideTriangleStripPackedVector(
			pkt.data(), count, carried_xy.data(), carried_count, xyof, scissor_cull, scissor_invalid, nativeres, false);

		const bool ok = (actual.accept[0] == expected.accept[0]) &&
		                (actual.accept[1] == expected.accept[1]) &&
		                (actual.accepted_count == expected.accepted_count) &&
		                actual.draw_rect.eq(expected.draw_rect);
		if (!ok)
		{
			FAIL() << "Mismatch at seed=" << kSeed << " iter=" << iter
				   << " count=" << count << " carried=" << carried_count
				   << " nativeres=" << nativeres << " scissor_invalid=" << scissor_invalid;
		}

		const u32 possible_tris = (count + std::min<u32>(carried_count, 2u) >= 3u) ? std::min<u32>(count, count + std::min<u32>(carried_count, 2u) - 2u) : 0u;
		total_accepted += actual.accepted_count;
		total_rejected += (possible_tris - actual.accepted_count);
	}

	EXPECT_GT(total_accepted, 100000ull);
	EXPECT_GT(total_rejected, 100000ull);
}

TEST(GSKickStripDecideTests, HeapBoundaryNoOutOfBoundsRead)
{
	const std::array<u32, 12> counts = {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 126u, 127u, 128u};
	const GSVector4i xyof(100, 200, 100, 200);
	const GSVector4i scissor_cull(-8, -8, 4096, 4096);
	const std::array<GSVector4i, 2> carried = {
		GSVector4i(16, 16, 16, 16),
		GSVector4i(80, 16, 80, 16),
	};

	for (const u32 count : counts)
	{
		std::vector<GIFPackedReg> exact_pkt(3u * count);
		for (u32 i = 0; i < count; ++i)
		{
			exact_pkt[3u * i + 2u].U32[0] = 100u + (i * 32u) + ((i & 1u) ? 16u : 0u);
			exact_pkt[3u * i + 2u].U32[1] = 200u + ((i & 1u) ? 64u : 0u);
			exact_pkt[3u * i + 2u].U32[2] = 0u;
			exact_pkt[3u * i + 2u].U32[3] = 0u;
		}

		for (u32 carried_count = 0; carried_count <= 2u; ++carried_count)
		{
			for (const bool nativeres : {false, true})
			{
				const GSChunkedKick::DecidedChunk expected = GSChunkedKick::DecideTriangleStripPacked(
					exact_pkt.data(), count, carried.data(), carried_count, xyof, scissor_cull, false, nativeres, false);
				const GSChunkedKick::DecidedChunk actual = GSChunkedKick::DecideTriangleStripPackedVector(
					exact_pkt.data(), count, carried.data(), carried_count, xyof, scissor_cull, false, nativeres, false);

				EXPECT_EQ(actual.accept[0], expected.accept[0]);
				EXPECT_EQ(actual.accept[1], expected.accept[1]);
				EXPECT_EQ(actual.accepted_count, expected.accepted_count);
				EXPECT_TRUE(actual.draw_rect.eq(expected.draw_rect));
			}
		}
	}
}

#endif // ARCH_ARM64
