// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSVertexKickChunked.h"

#include <algorithm>
#include <bit>
#include <climits>

#if defined(ARCH_ARM64)
#include <arm_neon.h>
#endif

namespace GSChunkedKick
{

#if defined(ARCH_ARM64)

	template <bool nativeres>
	__forceinline_odr DecidedChunk DecideTriangleStripVectorImpl(
		const GIFPackedReg* RESTRICT r,
		u32 n,
		const GSVector4i* carried_xy,
		u32 carried_count,
		const GSVector4i& xyof,
		const GSVector4i& scissor_cull)
	{
		DecidedChunk result;

		const int32x4_t xyof_x = vdupq_n_s32(xyof.x);
		const int32x4_t xyof_y = vdupq_n_s32(xyof.y);

		const int32x4_t cull_x = vdupq_n_s32(scissor_cull.x);
		const int32x4_t cull_y = vdupq_n_s32(scissor_cull.y);
		const int32x4_t cull_z = vdupq_n_s32(scissor_cull.z);
		const int32x4_t cull_w = vdupq_n_s32(scissor_cull.w);

		// Precomputed native-resolution cull bounds in 1/16-pixel units:
		// 16*a < cull_end   <=> a < (cull_end + 15) >> 4
		// 16*b + 1 >= cull_start <=> 16*b + 2 > cull_start <=> b >= (cull_start + 14) >> 4
		const int32x4_t native_cull_end_x = vshrq_n_s32(vaddq_s32(cull_z, vdupq_n_s32(15)), 4);
		const int32x4_t native_cull_end_y = vshrq_n_s32(vaddq_s32(cull_w, vdupq_n_s32(15)), 4);
		const int32x4_t native_cull_start_x = vshrq_n_s32(vaddq_s32(cull_x, vdupq_n_s32(14)), 4);
		const int32x4_t native_cull_start_y = vshrq_n_s32(vaddq_s32(cull_y, vdupq_n_s32(14)), 4);

		const uint32x4_t mask_16 = vdupq_n_u32(0xFFFFu);
		const uint32x4_t mask_skip = vdupq_n_u32(0x8000u);
		const int32x4_t v_15 = vdupq_n_s32(15);
		const int32x4_t v_1 = vdupq_n_s32(1);
		const uint32x4_t bit_weights = {1u, 2u, 4u, 8u};
		const uint32x4_t lane_idx = {0u, 1u, 2u, 3u};

		const u32 clamped_carried = std::min<u32>(carried_count, 2u);
		const u32 valid_start = 2u - clamped_carried;
		const uint32x4_t first_valid = vcleq_u32(vdupq_n_u32(valid_start), lane_idx);

		int32x4_t prev_x = vdupq_n_s32(0);
		int32x4_t prev_y = vdupq_n_s32(0);
		uint32x4_t prev_eq01 = vdupq_n_u32(0);

		if (clamped_carried == 2u)
		{
			prev_x = vsetq_lane_s32(carried_xy[0].x, prev_x, 2);
			prev_x = vsetq_lane_s32(carried_xy[1].x, prev_x, 3);
			prev_y = vsetq_lane_s32(carried_xy[0].y, prev_y, 2);
			prev_y = vsetq_lane_s32(carried_xy[1].y, prev_y, 3);
			const u32 carried_eq = (carried_xy[0].x == carried_xy[1].x && carried_xy[0].y == carried_xy[1].y) ? 0xFFFFFFFFu : 0u;
			prev_eq01 = vdupq_n_u32(carried_eq);
		}
		else if (clamped_carried == 1u)
		{
			prev_x = vsetq_lane_s32(carried_xy[0].x, prev_x, 3);
			prev_y = vsetq_lane_s32(carried_xy[0].y, prev_y, 3);
		}

		int32x4_t acc_min_x = vdupq_n_s32(INT32_MAX);
		int32x4_t acc_min_y = vdupq_n_s32(INT32_MAX);
		int32x4_t acc_max_x = vdupq_n_s32(INT32_MIN);
		int32x4_t acc_max_y = vdupq_n_s32(INT32_MIN);

		const auto step = [&](u32 i, uint32x4_t q0, uint32x4_t q1, uint32x4_t q2, uint32x4_t q3, uint32x4_t valid) __attribute__((always_inline))
		{
			const uint32x4_t lo0 = vuzp1q_u32(q0, q1);
			const uint32x4_t hi0 = vuzp2q_u32(q0, q1);
			const uint32x4_t lo1 = vuzp1q_u32(q2, q3);
			const uint32x4_t hi1 = vuzp2q_u32(q2, q3);

			const int32x4_t x = vsubq_s32(vreinterpretq_s32_u32(vandq_u32(vuzp1q_u32(lo0, lo1), mask_16)), xyof_x);
			const int32x4_t y = vsubq_s32(vreinterpretq_s32_u32(vandq_u32(vuzp1q_u32(hi0, hi1), mask_16)), xyof_y);
			const uint32x4_t w = vuzp2q_u32(hi0, hi1);

			const int32x4_t x1 = vextq_s32(prev_x, x, 3);
			const int32x4_t x2 = vextq_s32(prev_x, x, 2);
			const int32x4_t y1 = vextq_s32(prev_y, y, 3);
			const int32x4_t y2 = vextq_s32(prev_y, y, 2);

			const uint32x4_t eq01 = vandq_u32(vceqq_s32(x, x1), vceqq_s32(y, y1));
			const uint32x4_t eq02 = vandq_u32(vceqq_s32(x, x2), vceqq_s32(y, y2));
			const uint32x4_t eq12 = vextq_u32(prev_eq01, eq01, 3);

			const int32x4_t mnx = vminq_s32(x, vminq_s32(x1, x2));
			const int32x4_t mxx = vmaxq_s32(x, vmaxq_s32(x1, x2));
			const int32x4_t mny = vminq_s32(y, vminq_s32(y1, y2));
			const int32x4_t mxy = vmaxq_s32(y, vmaxq_s32(y1, y2));

			uint32x4_t box_ok;
			int32x4_t rect_min_x;
			int32x4_t rect_min_y;
			int32x4_t rect_max_x;
			int32x4_t rect_max_y;

			// Once scissor_cull is non-empty (cull.x < cull.z, cull.y < cull.w) and bbox is non-empty
			// (bbox.x < bbox.z, bbox.y < bbox.w), bbox_ex.rintersects(scissor_cull) is
			// max(bbox.x, cull.x) < min(bbox.z + 1, cull.z) && max(bbox.y, cull.y) < min(bbox.w + 1, cull.w),
			// which reduces to bbox.x < cull.z && bbox.z >= cull.x (and the same for y).
			if constexpr (nativeres)
			{
				const int32x4_t ax = vshrq_n_s32(vaddq_s32(mnx, v_15), 4);
				const int32x4_t bx = vshrq_n_s32(vsubq_s32(mxx, v_1), 4);
				const int32x4_t ay = vshrq_n_s32(vaddq_s32(mny, v_15), 4);
				const int32x4_t by = vshrq_n_s32(vsubq_s32(mxy, v_1), 4);

				const uint32x4_t ok_x = vandq_u32(vcleq_s32(ax, bx),
					vandq_u32(vcltq_s32(ax, native_cull_end_x), vcgeq_s32(bx, native_cull_start_x)));
				const uint32x4_t ok_y = vandq_u32(vcleq_s32(ay, by),
					vandq_u32(vcltq_s32(ay, native_cull_end_y), vcgeq_s32(by, native_cull_start_y)));

				box_ok = vandq_u32(ok_x, ok_y);
				rect_min_x = ax;
				rect_min_y = ay;
				rect_max_x = bx;
				rect_max_y = by;
			}
			else
			{
				const int32x4_t max_x = vsubq_s32(vsubq_s32(mxx, v_1), vreinterpretq_s32_u32(vtstq_s32(mxx, v_15)));
				const int32x4_t max_y = vsubq_s32(vsubq_s32(mxy, v_1), vreinterpretq_s32_u32(vtstq_s32(mxy, v_15)));

				const uint32x4_t ok_x = vandq_u32(vcltq_s32(mnx, max_x),
					vandq_u32(vcltq_s32(mnx, cull_z), vcgeq_s32(max_x, cull_x)));
				const uint32x4_t ok_y = vandq_u32(vcltq_s32(mny, max_y),
					vandq_u32(vcltq_s32(mny, cull_w), vcgeq_s32(max_y, cull_y)));

				box_ok = vandq_u32(ok_x, ok_y);
				rect_min_x = mnx;
				rect_min_y = mny;
				rect_max_x = mxx;
				rect_max_y = mxy;
			}

			const uint32x4_t not_skip = vceqq_u32(vandq_u32(w, mask_skip), vdupq_n_u32(0));
			const uint32x4_t not_degen = vmvnq_u32(vorrq_u32(eq01, vorrq_u32(eq02, eq12)));
			const uint32x4_t accept = vandq_u32(vandq_u32(valid, not_skip), vandq_u32(box_ok, not_degen));

			acc_min_x = vminq_s32(acc_min_x, vbslq_s32(accept, rect_min_x, vdupq_n_s32(INT32_MAX)));
			acc_min_y = vminq_s32(acc_min_y, vbslq_s32(accept, rect_min_y, vdupq_n_s32(INT32_MAX)));
			acc_max_x = vmaxq_s32(acc_max_x, vbslq_s32(accept, rect_max_x, vdupq_n_s32(INT32_MIN)));
			acc_max_y = vmaxq_s32(acc_max_y, vbslq_s32(accept, rect_max_y, vdupq_n_s32(INT32_MIN)));

			const u32 bits = vaddvq_u32(vandq_u32(accept, bit_weights));
			result.accept[i >> 6] |= static_cast<u64>(bits) << (i & 63);

			prev_x = x;
			prev_y = y;
			prev_eq01 = eq01;
		};

		u32 i = 0;
		for (; i + 4u <= n; i += 4u)
		{
			const uint32x4_t q0 = vld1q_u32(&r[3 * (i + 0u) + 2].U32[0]);
			const uint32x4_t q1 = vld1q_u32(&r[3 * (i + 1u) + 2].U32[0]);
			const uint32x4_t q2 = vld1q_u32(&r[3 * (i + 2u) + 2].U32[0]);
			const uint32x4_t q3 = vld1q_u32(&r[3 * (i + 3u) + 2].U32[0]);
			const uint32x4_t valid = (i == 0u) ? first_valid : vdupq_n_u32(0xFFFFFFFFu);
			step(i, q0, q1, q2, q3, valid);
		}

		const u32 rem = n - i;
		if (rem > 0u)
		{
			const uint32x4_t zero = vdupq_n_u32(0);
			const uint32x4_t q0 = vld1q_u32(&r[3 * (i + 0u) + 2].U32[0]);
			const uint32x4_t q1 = (rem > 1u) ? vld1q_u32(&r[3 * (i + 1u) + 2].U32[0]) : zero;
			const uint32x4_t q2 = (rem > 2u) ? vld1q_u32(&r[3 * (i + 2u) + 2].U32[0]) : zero;
			const uint32x4_t q3 = zero;
			const uint32x4_t tail_valid = vcltq_u32(lane_idx, vdupq_n_u32(rem));
			const uint32x4_t valid = (i == 0u) ? vandq_u32(first_valid, tail_valid) : tail_valid;
			step(i, q0, q1, q2, q3, valid);
		}

		result.accepted_count = static_cast<u32>(std::popcount(result.accept[0]) + std::popcount(result.accept[1]));
		if (result.accepted_count > 0u)
		{
			const int min_x = vminvq_s32(acc_min_x);
			const int min_y = vminvq_s32(acc_min_y);
			const int max_x = vmaxvq_s32(acc_max_x);
			const int max_y = vmaxvq_s32(acc_max_y);

			// In nativeres, rect_min = (mn + 15) >> 4 = (16*a) >> 4 and rect_max = (mx - 1) >> 4.
			// In non-native, min_r = mn >> 4 and max_r = (max' >> 4) + 1 = ((mx - 1) >> 4) + 1.
			// Both mappings are monotonically non-decreasing, so min/max commute with the final shift.
			if constexpr (nativeres)
				result.draw_rect = GSVector4i(min_x, min_y, max_x + 1, max_y + 1);
			else
				result.draw_rect = GSVector4i(min_x >> 4, min_y >> 4, ((max_x - 1) >> 4) + 1, ((max_y - 1) >> 4) + 1);
		}

		return result;
	}

#endif // ARCH_ARM64

	// Caller guarantees xyof.x == xyof.z, xyof.y == xyof.w, and the same for carried_xy
	// (GSDrawingContext.cpp:98 builds xyof with .xyxy()).
	// needs proper testing
	__forceinline_odr DecidedChunk DecideTriangleStripPackedVector(
		const GIFPackedReg* RESTRICT r,
		u32 count,
		const GSVector4i* carried_xy,
		u32 carried_count,
		const GSVector4i& xyof,
		const GSVector4i& scissor_cull,
		bool scissor_invalid,
		bool nativeres,
		bool aa1_expand = false)
	{
#if defined(ARCH_ARM64)
		if (aa1_expand)
			return DecideTriangleStripPacked(r, count, carried_xy, carried_count, xyof, scissor_cull, scissor_invalid, nativeres, aa1_expand);

		const u32 n = std::min<u32>(count, kMaxChunkVertices);
		if (n == 0u || scissor_invalid || scissor_cull.x >= scissor_cull.z || scissor_cull.y >= scissor_cull.w)
			return DecidedChunk{};

		if (nativeres)
			return DecideTriangleStripVectorImpl<true>(r, n, carried_xy, carried_count, xyof, scissor_cull);
		else
			return DecideTriangleStripVectorImpl<false>(r, n, carried_xy, carried_count, xyof, scissor_cull);
#else
		return DecideTriangleStripPacked(r, count, carried_xy, carried_count, xyof, scissor_cull, scissor_invalid, nativeres, aa1_expand);
#endif
	}

} // namespace GSChunkedKick
