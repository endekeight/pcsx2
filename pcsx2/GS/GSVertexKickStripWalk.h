// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSVertexKickChunked.h"

#include <bit>

namespace GSChunkedKick
{

	// Why one forward walk is enough:
	// The slot of vertex v in PlanTriangleStrip is `base + v`, where `base` starts at `tail0`
	// and changes only when an accepted triangle finds `next < head` (compaction). After an
	// accepted triangle, `next - head == 2`, and each rejected vertex increments `head` by 1,
	// so `next < head` requires at least three rejected vertices since the last accepted one.
	// Two accepted triangles i < j with j - i >= 4 use vertices up to i and from j - 2 on,
	// so they share no vertex. Thus no vertex ever needs two slots. Accepted triangles with
	// gap j - i <= 3 form a contiguous run whose vertices from the first triangle's first
	// vertex to the last triangle's last vertex are all needed and contiguous. Compaction
	// occurs only between runs, or at the chunk's first accepted triangle if `next0 < head0`.

	struct StripWalkResult
	{
		u32 head, tail, next, itail;
		u32 pre_copy_dst, pre_copy_count;
		u32 trailing_from, trailing_to, trailing_slot;
		u32 converted;
	};

	// needs proper testing
	__forceinline_odr StripWalkResult WalkTriangleStripChunk(
		const GIFPackedReg* RESTRICT r,
		u32 count,
		const u64 accept[2],
		bool convert_trailing,
		u32 uv,
		const GSVector4i& xyof,
		DepthLimitMode depth_limit,
		u32 head0,
		u32 tail0,
		u32 next0,
		u32 itail0,
		GSVertex* RESTRICT vtx_buff,
		u16* RESTRICT idx_buff,
		GSVector4i xy_ring[4],
		u32& xy_tail,
		GSVertex& last_v,
		float& last_q)
	{
		const u32 pending0 = tail0 - head0;
		pxAssert(pending0 <= 2);

		const u32 n = std::min<u32>(count, kMaxChunkVertices);
		if (n == 0)
		{
			StripWalkResult res;
			res.head = head0;
			res.tail = tail0;
			res.next = next0;
			res.itail = itail0;
			res.pre_copy_dst = 0;
			res.pre_copy_count = 0;
			res.trailing_from = 0;
			res.trailing_to = 0;
			res.trailing_slot = 0;
			res.converted = 0;
			return res;
		}

		u32 base = tail0;
		u32 next = next0;
		u32 itail = itail0;
		u32 done = 0;
		u32 converted = 0;
		u32 pre_copy_dst = 0;
		u32 pre_copy_count = 0;

		u64 words[2] = {accept[0], accept[1]};
		words[0] &= (~0ULL << (2u - pending0));
		if (n <= 64u)
		{
			words[0] &= (n == 64u) ? ~0ULL : ((1ULL << n) - 1ULL);
			words[1] = 0;
		}
		else
		{
			words[1] &= (n == 128u) ? ~0ULL : ((1ULL << (n - 64u)) - 1ULL);
		}

		const auto next_accepted = [&words]() -> u32 {
			if (words[0] != 0)
			{
				const u32 bit = static_cast<u32>(std::countr_zero(words[0]));
				words[0] &= words[0] - 1;
				return bit;
			}
			if (words[1] != 0)
			{
				const u32 bit = static_cast<u32>(std::countr_zero(words[1]));
				words[1] &= words[1] - 1;
				return 64u + bit;
			}
			return ~0u;
		};

		u32 i = next_accepted();
		while (i != ~0u)
		{
			const u32 head = base + i - 2u;
			if (next < head)
			{
				if (i < 2u)
				{
					pre_copy_dst = next;
					pre_copy_count = 2u - i;
					for (u32 c = 0; c < pre_copy_count; ++c)
						vtx_buff[next + c] = vtx_buff[head + c];
				}
				base = next + 2u - i;
			}

			const u32 first = (i >= 2u) ? (i - 2u) : 0u;
			u32 last = i;
			do
			{
				const u32 slot = base + i - 2u;
				idx_buff[itail + 0] = static_cast<u16>(slot + 0);
				idx_buff[itail + 1] = static_cast<u16>(slot + 1);
				idx_buff[itail + 2] = static_cast<u16>(slot + 2);
				itail += 3u;
				last = i;
				i = next_accepted();
			} while (i - last <= 3u);

			for (u32 v = first; v <= last; ++v)
				ConvertPackedSTQRGBAXYZF2Vertex(r + 3u * v, uv, depth_limit, vtx_buff[base + v]);

			converted += last + 1u - first;
			next = base + last + 1u;
			done = last + 1u;
		}

		const u32 tail = base + n;
		const u32 head = tail - std::min<u32>(pending0 + n, 2u);
		const u32 trailing_from = done;
		const u32 trailing_to = n;
		const u32 trailing_slot = base + done;

		const u32 start = convert_trailing ? done : std::max<u32>(done, n - std::min<u32>(tail - head, n));
		for (u32 v = start; v < n; ++v)
			ConvertPackedSTQRGBAXYZF2Vertex(r + 3u * v, uv, depth_limit, vtx_buff[base + v]);
		converted += n - start;

		// The last vertex (n - 1) is always converted into vtx_buff[tail - 1]: either it was
		// part of the final accepted run (done == n), or it lies in [start, n) because
		// convert_trailing is true or at least one vertex is always carried out (tail - head >= 1).
		const u32 last_idx = n - 1u;
		last_v = vtx_buff[tail - 1u];
		last_q = r[3u * last_idx].STQ.Q;

		const u32 ring_writes = std::min<u32>(n, 4u);
		const u32 start_i = n - ring_writes;
		for (u32 k = 0; k < ring_writes; ++k)
		{
			const u32 v = start_i + k;
			const int rx = static_cast<int>(r[3u * v + 2u].XYZF2.X);
			const int ry = static_cast<int>(r[3u * v + 2u].XYZF2.Y);
			const GSVector4i xy = GSVector4i(rx, ry, rx, ry).sub32(xyof);
			xy_ring[(xy_tail + start_i + k) & 3u] = xy;
		}
		xy_tail += n;

		StripWalkResult res;
		res.head = head;
		res.tail = tail;
		res.next = next;
		res.itail = itail;
		res.pre_copy_dst = pre_copy_dst;
		res.pre_copy_count = pre_copy_count;
		res.trailing_from = trailing_from;
		res.trailing_to = trailing_to;
		res.trailing_slot = trailing_slot;
		res.converted = converted;
		return res;
	}

} // namespace GSChunkedKick
