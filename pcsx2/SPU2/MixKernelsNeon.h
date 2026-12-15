// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "SPU2/defs.h"
#include "SPU2/interpolate_table.h"

#include "common/Assertions.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

namespace SPU2MixKernels
{
	static __forceinline s32 InterpolateVoiceScalar(const s32 decode_fifo[32], u32 dec_pos_read, int phase)
	{
		s32 out = 0;
		out += (interpTable[phase][0] * decode_fifo[(dec_pos_read + 0) % 32]) >> 15;
		out += (interpTable[phase][1] * decode_fifo[(dec_pos_read + 1) % 32]) >> 15;
		out += (interpTable[phase][2] * decode_fifo[(dec_pos_read + 2) % 32]) >> 15;
		out += (interpTable[phase][3] * decode_fifo[(dec_pos_read + 3) % 32]) >> 15;
		return out;
	}

	static __forceinline s32 ApplyVolumeScalar(s32 data, s32 volume)
	{
		return (volume * data) >> 15;
	}

	static __forceinline StereoOut32 ApplyVolumeScalar(const StereoOut32& data, s32 vol_left, s32 vol_right)
	{
		return StereoOut32(
			ApplyVolumeScalar(data.Left, vol_left),
			ApplyVolumeScalar(data.Right, vol_right));
	}

	__forceinline_odr bool CalculateAdsrDeferred(V_ADSR& adsr)
	{
		pxAssume(adsr.Phase != V_ADSR::PHASE_STOPPED);

		const auto& p = adsr.CachedPhases.at(adsr.Phase);

		u32 counter_inc = 0x8000 >> std::max(0, p.Shift - 11);
		if (p.Exp && !p.Decr && adsr.Value > 0x6000)
		{
			counter_inc >>= 2;
		}

		counter_inc = std::max<u32>(1, counter_inc);
		adsr.Counter += counter_inc;

		if (adsr.Counter >= 0x8000)
		{
			adsr.Counter = 0;
			s32 level_inc = p.Step << std::max(0, 11 - p.Shift);
			if (p.Exp && p.Decr)
			{
				level_inc = (s16)((level_inc * adsr.Value) >> 15);
			}
			adsr.Value = std::clamp<s32>(adsr.Value + level_inc, 0, INT16_MAX);
		}

		if (adsr.Phase == V_ADSR::PHASE_SUSTAIN)
		{
			return adsr.Value != 0;
		}

		if ((!p.Decr && adsr.Value >= p.Target) || (p.Decr && adsr.Value <= p.Target))
		{
			adsr.Phase++;
		}

		return adsr.Phase <= V_ADSR::PHASE_RELEASE;
	}

#if defined(__aarch64__) || defined(_M_ARM64)
	static __forceinline s32 InterpolateVoiceNeon(const s32 decode_fifo[32], u32 dec_pos_read, int phase)
	{
		const int16x4_t c16 = vld1_s16(interpTable[phase].data());
		const int32x4_t coefs = vmovl_s16(c16);

		const u32 pos = dec_pos_read & 31;
		int32x4_t samples;
		if (pos <= 28)
		{
			samples = vld1q_s32(&decode_fifo[pos]);
		}
		else
		{
			alignas(16) const s32 wrapped[4] = {
				decode_fifo[pos],
				decode_fifo[(pos + 1) & 31],
				decode_fifo[(pos + 2) & 31],
				decode_fifo[(pos + 3) & 31],
			};
			samples = vld1q_s32(wrapped);
		}

		const int32x4_t prod = vmulq_s32(coefs, samples);
		const int32x4_t shifted = vshrq_n_s32(prod, 15);
		return vaddvq_s32(shifted);
	}

	static_assert(offsetof(StereoOut32, Right) == offsetof(StereoOut32, Left) + sizeof(s32),
		"StereoOut32::Left and Right must be contiguous s32 fields");

	static __forceinline StereoOut32 ApplyVolumeNeon(const StereoOut32& data, s32 vol_left, s32 vol_right)
	{
		const int32x2_t d = vld1_s32(&data.Left);
		const int32x2_t v = {vol_left, vol_right};
		const int32x2_t prod = vmul_s32(d, v);
		const int32x2_t shifted = vshr_n_s32(prod, 15);
		return StereoOut32(vget_lane_s32(shifted, 0), vget_lane_s32(shifted, 1));
	}

	static __forceinline s32 ReverbDownsampleNeon(const s16* buf, int index, const s16 coefs[48])
	{
		int16x8_t acc = vqrdmulhq_s16(vld1q_s16(&buf[index]), vld1q_s16(&coefs[0]));
		acc = vqaddq_s16(acc, vqrdmulhq_s16(vld1q_s16(&buf[index + 8]), vld1q_s16(&coefs[8])));
		acc = vqaddq_s16(acc, vqrdmulhq_s16(vld1q_s16(&buf[index + 16]), vld1q_s16(&coefs[16])));
		acc = vqaddq_s16(acc, vqrdmulhq_s16(vld1q_s16(&buf[index + 24]), vld1q_s16(&coefs[24])));
		acc = vqaddq_s16(acc, vqrdmulhq_s16(vld1q_s16(&buf[index + 32]), vld1q_s16(&coefs[32])));

		acc = vqaddq_s16(vuzp1q_s16(acc, acc), vuzp2q_s16(acc, acc));
		acc = vqaddq_s16(vuzp1q_s16(acc, acc), vuzp2q_s16(acc, acc));
		acc = vqaddq_s16(vuzp1q_s16(acc, acc), vuzp2q_s16(acc, acc));

		return vgetq_lane_s16(acc, 0);
	}

	static __forceinline StereoOut32 ReverbUpsampleNeon(const s16* left_buf, const s16* right_buf, int index, const s16 coefs[48])
	{
		int16x8_t c = vld1q_s16(&coefs[0]);
		int16x8_t lacc = vqrdmulhq_s16(vld1q_s16(&left_buf[index]), c);
		int16x8_t racc = vqrdmulhq_s16(vld1q_s16(&right_buf[index]), c);

		c = vld1q_s16(&coefs[8]);
		lacc = vqaddq_s16(lacc, vqrdmulhq_s16(vld1q_s16(&left_buf[index + 8]), c));
		racc = vqaddq_s16(racc, vqrdmulhq_s16(vld1q_s16(&right_buf[index + 8]), c));

		c = vld1q_s16(&coefs[16]);
		lacc = vqaddq_s16(lacc, vqrdmulhq_s16(vld1q_s16(&left_buf[index + 16]), c));
		racc = vqaddq_s16(racc, vqrdmulhq_s16(vld1q_s16(&right_buf[index + 16]), c));

		c = vld1q_s16(&coefs[24]);
		lacc = vqaddq_s16(lacc, vqrdmulhq_s16(vld1q_s16(&left_buf[index + 24]), c));
		racc = vqaddq_s16(racc, vqrdmulhq_s16(vld1q_s16(&right_buf[index + 24]), c));

		c = vld1q_s16(&coefs[32]);
		lacc = vqaddq_s16(lacc, vqrdmulhq_s16(vld1q_s16(&left_buf[index + 32]), c));
		racc = vqaddq_s16(racc, vqrdmulhq_s16(vld1q_s16(&right_buf[index + 32]), c));

		lacc = vqaddq_s16(vuzp1q_s16(lacc, lacc), vuzp2q_s16(lacc, lacc));
		lacc = vqaddq_s16(vuzp1q_s16(lacc, lacc), vuzp2q_s16(lacc, lacc));
		lacc = vqaddq_s16(vuzp1q_s16(lacc, lacc), vuzp2q_s16(lacc, lacc));

		racc = vqaddq_s16(vuzp1q_s16(racc, racc), vuzp2q_s16(racc, racc));
		racc = vqaddq_s16(vuzp1q_s16(racc, racc), vuzp2q_s16(racc, racc));
		racc = vqaddq_s16(vuzp1q_s16(racc, racc), vuzp2q_s16(racc, racc));

		return StereoOut32(vgetq_lane_s16(lacc, 0), vgetq_lane_s16(racc, 0));
	}
#endif
} // namespace SPU2MixKernels
