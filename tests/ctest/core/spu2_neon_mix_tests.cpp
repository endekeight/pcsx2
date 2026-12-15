// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "SPU2/MixKernelsNeon.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <random>

namespace
{
	constexpr std::array<s16, 48> kDownCoefs = {
		-1, 0, 2, 0, -10, 0, 35, 0, -103, 0, 266, 0, -616, 0, 1332, 0,
		-2960, 0, 10246, 16384, 10246, 0, -2960, 0, 1332, 0, -616, 0, 266, 0, -103, 0,
		35, 0, -10, 0, 2, 0, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0};

	constexpr std::array<s16, 48> makeUpCoefs()
	{
		std::array<s16, 48> ret = {};
		for (u32 i = 0; i < 39; i++)
		{
			ret[i] = static_cast<s16>(std::clamp<s32>(kDownCoefs[i] * 2, INT16_MIN, INT16_MAX));
		}
		return ret;
	}

	constexpr std::array<s16, 48> kUpCoefs = makeUpCoefs();

	// Verbatim copy of shipping ADSR.cpp:41-92 for both flag states.
	bool ReferenceAdsrCalculate(V_ADSR& adsr)
	{
		pxAssume(adsr.Phase != V_ADSR::PHASE_STOPPED);

		auto& p = adsr.CachedPhases.at(adsr.Phase);

		u32 counter_inc = 0x8000 >> std::max(0, p.Shift - 11);
		s32 level_inc = p.Step << std::max(0, 11 - p.Shift);

		if (p.Exp)
		{
			if (!p.Decr && adsr.Value > 0x6000)
			{
				counter_inc >>= 2;
			}

			if (p.Decr)
			{
				level_inc = (s16)((level_inc * adsr.Value) >> 15);
			}
		}

		counter_inc = std::max<u32>(1, counter_inc);
		adsr.Counter += counter_inc;

		if (adsr.Counter >= 0x8000)
		{
			adsr.Counter = 0;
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

		if (adsr.Phase > V_ADSR::PHASE_RELEASE)
		{
			return false;
		}

		return true;
	}

	V_ADSR MakeAdsrConfig(u8 attack_shift, u8 decay_shift, u8 sustain_shift, u8 release_shift,
		bool attack_exp, bool sustain_exp, bool sustain_decr, bool release_exp, u8 sustain_level)
	{
		V_ADSR adsr = {};
		adsr.SustainLevel = sustain_level;
		adsr.DecayShift = decay_shift;
		adsr.AttackStep = 1;
		adsr.AttackShift = attack_shift;
		adsr.AttackMode = attack_exp ? 1 : 0;
		adsr.ReleaseShift = release_shift;
		adsr.ReleaseMode = release_exp ? 1 : 0;
		adsr.SustainStep = 2;
		adsr.SustainShift = sustain_shift;
		adsr.SustainDir = sustain_decr ? 1 : 0;
		adsr.SustainMode = sustain_exp ? 1 : 0;
		adsr.UpdateCache();
		adsr.Attack();
		return adsr;
	}

	void AssertAdsrMatch(const V_ADSR& a, const V_ADSR& b, bool ret_a, bool ret_b, const char* label)
	{
		ASSERT_EQ(ret_a, ret_b) << label;
		ASSERT_EQ(a.Counter, b.Counter) << label;
		ASSERT_EQ(a.Value, b.Value) << label;
		ASSERT_EQ(a.Phase, b.Phase) << label;
	}

	s32 WrapMulShift15(s32 a, s32 b)
	{
		return static_cast<s32>(static_cast<u32>(a) * static_cast<u32>(b)) >> 15;
	}

	s32 InterpolateVoiceWrapOracle(const s32 decode_fifo[32], u32 dec_pos_read, int phase)
	{
		s32 out = 0;
		for (int i = 0; i < 4; i++)
		{
			out += WrapMulShift15(interpTable[phase][i], decode_fifo[(dec_pos_read + i) % 32]);
		}
		return out;
	}
} // namespace

TEST(Spu2NeonMix, InterpolateVoice_AllPhasesAndWrap)
{
#if !defined(__aarch64__) && !defined(_M_ARM64)
	GTEST_SKIP() << "ARM64 NEON not available on this host";
#else
	std::mt19937 rng(0x12345678u);
	std::uniform_int_distribution<s32> dist_s16(INT16_MIN, INT16_MAX);
	std::uniform_int_distribution<s32> dist_s32(INT32_MIN / 2, INT32_MAX / 2);

	s32 fifo_s16[32] = {};
	s32 fifo_s32[32] = {};
	for (int i = 0; i < 32; i++)
	{
		fifo_s16[i] = dist_s16(rng);
		fifo_s32[i] = dist_s32(rng);
	}

	for (u32 pos = 0; pos < 32; pos++)
	{
		for (int phase = 0; phase < 256; phase++)
		{
			EXPECT_EQ(SPU2MixKernels::InterpolateVoiceNeon(fifo_s16, pos, phase),
				SPU2MixKernels::InterpolateVoiceScalar(fifo_s16, pos, phase))
				<< "s16 pos=" << pos << " phase=" << phase;
			EXPECT_EQ(SPU2MixKernels::InterpolateVoiceNeon(fifo_s32, pos, phase),
				SPU2MixKernels::InterpolateVoiceScalar(fifo_s32, pos, phase))
				<< "s32 pos=" << pos << " phase=" << phase;
		}
	}
#endif
}

TEST(Spu2NeonMix, InterpolateVoice_ExtremeSamples)
{
#if !defined(__aarch64__) && !defined(_M_ARM64)
	GTEST_SKIP() << "ARM64 NEON not available on this host";
#else
	const std::array<s32, 6> extremes = {INT16_MIN, INT16_MAX, INT32_MIN, INT32_MAX, -1, 0};
	s32 fifo[32] = {};
	for (int i = 0; i < 32; i++)
	{
		fifo[i] = extremes[i % extremes.size()];
		if ((i & 1) != 0 && fifo[i] != INT32_MIN)
		{
			fifo[i] = -fifo[i];
		}
	}

	const std::array<u32, 6> positions = {0, 28, 29, 30, 31, 0xFFFFFFFFu};
	for (u32 pos : positions)
	{
		for (int phase = 0; phase < 256; phase++)
		{
			const s32 neon = SPU2MixKernels::InterpolateVoiceNeon(fifo, pos, phase);
			const s32 scalar = SPU2MixKernels::InterpolateVoiceScalar(fifo, pos, phase);
			const s32 wrap = InterpolateVoiceWrapOracle(fifo, pos, phase);
			EXPECT_EQ(neon, scalar) << "pos=" << pos << " phase=" << phase;
			EXPECT_EQ(neon, wrap) << "pos=" << pos << " phase=" << phase;
		}
	}
#endif
}

TEST(Spu2NeonMix, ApplyVolume_StereoAndOverflow)
{
#if !defined(__aarch64__) && !defined(_M_ARM64)
	GTEST_SKIP() << "ARM64 NEON not available on this host";
#else
	struct Case
	{
		s32 left;
		s32 right;
		s32 vol_left;
		s32 vol_right;
	};

	const std::array<Case, 8> cases = {{
		{0, 0, 0, 0},
		{12345, -23456, 0x3fff, -0x4000},
		{INT16_MAX, INT16_MIN, INT16_MAX, INT16_MIN},
		{INT32_MAX, INT32_MIN, 0x7fff, 0x7fff},
		{0x40000000, -0x40000000, 0x4000, 0x4000},
		{0x100000, -0x100000, 0x7fff, -0x8000},
		{INT32_MAX, INT32_MIN, -1, 1},
		{0x00123456, -0x00654321, 0x5555, -0x3333},
	}};

	for (const auto& c : cases)
	{
		const StereoOut32 in(c.left, c.right);
		const StereoOut32 neon = SPU2MixKernels::ApplyVolumeNeon(in, c.vol_left, c.vol_right);
		const StereoOut32 scalar = SPU2MixKernels::ApplyVolumeScalar(in, c.vol_left, c.vol_right);
		EXPECT_EQ(neon.Left, scalar.Left);
		EXPECT_EQ(neon.Right, scalar.Right);
		EXPECT_EQ(neon.Left, WrapMulShift15(c.vol_left, c.left));
		EXPECT_EQ(neon.Right, WrapMulShift15(c.vol_right, c.right));
	}

	std::mt19937 rng(0x87654321u);
	std::uniform_int_distribution<s32> dist_data(INT32_MIN, INT32_MAX);
	std::uniform_int_distribution<s32> dist_vol(-0x8000, 0x7fff);
	for (int i = 0; i < 2000; i++)
	{
		const StereoOut32 in(dist_data(rng), dist_data(rng));
		const s32 vl = dist_vol(rng);
		const s32 vr = dist_vol(rng);
		const StereoOut32 neon = SPU2MixKernels::ApplyVolumeNeon(in, vl, vr);
		const StereoOut32 scalar = SPU2MixKernels::ApplyVolumeScalar(in, vl, vr);
		ASSERT_EQ(neon.Left, scalar.Left) << "i=" << i;
		ASSERT_EQ(neon.Right, scalar.Right) << "i=" << i;
	}
#endif
}

TEST(Spu2NeonMix, AdsrInline_FullEnvelopeAndAllShifts)
{
	// Full envelope progression from Attack -> Decay -> Sustain -> Release -> Stopped.
	for (int mode = 0; mode < 8; mode++)
	{
		const bool attack_exp = (mode & 1) != 0;
		const bool sustain_exp = (mode & 2) != 0;
		const bool sustain_decr = (mode & 4) != 0;

		V_ADSR ref = MakeAdsrConfig(4, 3, 5, 4, attack_exp, sustain_exp, sustain_decr, true, 7);
		V_ADSR def = ref;
		V_ADSR ship = ref;

		for (int tick = 0; tick < 5000; tick++)
		{
			if (tick == 1500 && ref.Phase != V_ADSR::PHASE_STOPPED)
			{
				ref.Release();
				def.Release();
				ship.Release();
			}
			if (ref.Phase == V_ADSR::PHASE_STOPPED)
			{
				break;
			}

			const bool r_ref = ReferenceAdsrCalculate(ref);
			const bool r_def = SPU2MixKernels::CalculateAdsrDeferred(def);
			const bool r_ship = ship.Calculate(0);
			AssertAdsrMatch(ref, def, r_ref, r_def, "deferred");
			AssertAdsrMatch(ref, ship, r_ref, r_ship, "shipping");
			if (!r_ref)
			{
				break;
			}
		}
	}

	// All shift values 0..31 across phases, including non-overflow ticks (Counter < 0x8000).
	for (u8 shift = 0; shift < 32; shift++)
	{
		for (int exp = 0; exp < 2; exp++)
		{
			for (int decr = 0; decr < 2; decr++)
			{
				V_ADSR ref = MakeAdsrConfig(shift, shift & 15, shift, shift, exp != 0, exp != 0, decr != 0, exp != 0, 8);
				if (decr != 0)
				{
					ref.Phase = V_ADSR::PHASE_SUSTAIN;
					ref.Value = 0x6800;
				}
				else
				{
					ref.Value = 0x6500;
				}
				V_ADSR def = ref;
				V_ADSR ship = ref;

				for (int tick = 0; tick < 128; tick++)
				{
					if (ref.Phase == V_ADSR::PHASE_STOPPED)
					{
						break;
					}
					const bool r_ref = ReferenceAdsrCalculate(ref);
					const bool r_def = SPU2MixKernels::CalculateAdsrDeferred(def);
					const bool r_ship = ship.Calculate(0);
					AssertAdsrMatch(ref, def, r_ref, r_def, "shift-deferred");
					AssertAdsrMatch(ref, ship, r_ref, r_ship, "shift-shipping");
					if (!r_ref)
					{
						break;
					}
				}

				// Seed Counter so the very next tick overflows (>= 0x8000) and run 4 ticks through it.
				V_ADSR ov_ref = MakeAdsrConfig(shift, shift & 15, shift, shift, exp != 0, exp != 0, decr != 0, exp != 0, 8);
				if (decr != 0)
				{
					ov_ref.Phase = V_ADSR::PHASE_SUSTAIN;
					ov_ref.Value = 0x6800;
				}
				else
				{
					ov_ref.Value = 0x6500;
				}
				const auto& ov_phase = ov_ref.CachedPhases.at(ov_ref.Phase);
				u32 counter_inc = 0x8000 >> std::max(0, static_cast<int>(ov_phase.Shift) - 11);
				if (ov_phase.Exp && !ov_phase.Decr && ov_ref.Value > 0x6000)
				{
					counter_inc >>= 2;
				}
				counter_inc = std::max<u32>(1, counter_inc);
				ov_ref.Counter = 0x8000u - counter_inc;
				const s32 initial_value = ov_ref.Value;

				V_ADSR ov_def = ov_ref;
				V_ADSR ov_ship = ov_ref;
				for (int tick = 0; tick < 4; tick++)
				{
					if (ov_ref.Phase == V_ADSR::PHASE_STOPPED)
					{
						break;
					}
					const bool r_ref = ReferenceAdsrCalculate(ov_ref);
					const bool r_def = SPU2MixKernels::CalculateAdsrDeferred(ov_def);
					const bool r_ship = ov_ship.Calculate(0);
					AssertAdsrMatch(ov_ref, ov_def, r_ref, r_def, "overflow-deferred");
					AssertAdsrMatch(ov_ref, ov_ship, r_ref, r_ship, "overflow-shipping");
					if (tick == 0)
					{
						EXPECT_NE(ov_ref.Value, initial_value)
							<< "shift=" << static_cast<int>(shift) << " exp=" << exp << " decr=" << decr;
					}
					if (!r_ref)
					{
						break;
					}
				}
			}

			// Seeded overflow check for release phase (linear and exponential) at every shift 0..31.
			V_ADSR rel_ref = MakeAdsrConfig(shift, shift & 15, shift, shift, exp != 0, exp != 0, false, exp != 0, 8);
			rel_ref.Phase = V_ADSR::PHASE_RELEASE;
			rel_ref.Value = 0x6800;
			const auto& rel_phase = rel_ref.CachedPhases.at(rel_ref.Phase);
			u32 rel_counter_inc = 0x8000 >> std::max(0, static_cast<int>(rel_phase.Shift) - 11);
			if (rel_phase.Exp)
			{
				if (!rel_phase.Decr && rel_ref.Value > 0x6000)
				{
					rel_counter_inc >>= 2;
				}
			}
			rel_counter_inc = std::max<u32>(1, rel_counter_inc);
			rel_ref.Counter = 0x8000u - rel_counter_inc;
			const s32 rel_initial_value = rel_ref.Value;

			V_ADSR rel_def = rel_ref;
			V_ADSR rel_ship = rel_ref;
			for (int tick = 0; tick < 4; tick++)
			{
				if (rel_ref.Phase == V_ADSR::PHASE_STOPPED)
				{
					break;
				}
				const bool r_ref = ReferenceAdsrCalculate(rel_ref);
				const bool r_def = SPU2MixKernels::CalculateAdsrDeferred(rel_def);
				const bool r_ship = rel_ship.Calculate(0);
				AssertAdsrMatch(rel_ref, rel_def, r_ref, r_def, "release-overflow-deferred");
				AssertAdsrMatch(rel_ref, rel_ship, r_ref, r_ship, "release-overflow-shipping");
				if (tick == 0)
				{
					EXPECT_NE(rel_ref.Value, rel_initial_value)
						<< "release shift=" << static_cast<int>(shift) << " exp=" << exp;
				}
				if (!r_ref)
				{
					break;
				}
			}
		}
	}
}

TEST(Spu2NeonMix, ReverbDownsample_RandomAndSaturating_AllPositions)
{
#if !defined(__aarch64__) && !defined(_M_ARM64)
	GTEST_SKIP() << "ARM64 NEON not available on this host";
#else
	auto core = std::make_unique<V_Core>();
	std::mt19937 rng(0xCAFEBABEu);
	std::uniform_int_distribution<s16> dist(INT16_MIN, INT16_MAX);

	for (int pattern = 0; pattern < 3; pattern++)
	{
		for (int ch = 0; ch < 2; ch++)
		{
			for (int i = 0; i < 128; i++)
			{
				if (pattern == 0)
					core->RevbDownBuf[ch][i] = dist(rng);
				else if (pattern == 1)
					core->RevbDownBuf[ch][i] = (i & 1) ? INT16_MAX : INT16_MIN;
				else
					core->RevbDownBuf[ch][i] = (i & 2) ? INT16_MAX : INT16_MIN;
			}
		}

		for (u32 pos = 0; pos < 64; pos++)
		{
			core->RevbSampleBufPos = pos;
			const int index = static_cast<int>((pos - 39) & 63);
			for (int right = 0; right < 2; right++)
			{
				const s32 neon = SPU2MixKernels::ReverbDownsampleNeon(
					core->RevbDownBuf[right], index, kDownCoefs.data());
				const s32 sse = isa_native::ReverbDownsample_sse(*core, right != 0);
				const s32 ship = isa_native::ReverbDownsample(*core, right != 0);
				EXPECT_EQ(neon, sse) << "pattern=" << pattern << " pos=" << pos << " right=" << right;
				EXPECT_EQ(ship, sse) << "pattern=" << pattern << " pos=" << pos << " right=" << right;
			}
		}
	}
#endif
}

TEST(Spu2NeonMix, ReverbUpsample_RandomAndSaturating_AllPositions)
{
#if !defined(__aarch64__) && !defined(_M_ARM64)
	GTEST_SKIP() << "ARM64 NEON not available on this host";
#else
	auto core = std::make_unique<V_Core>();
	std::mt19937 rng(0xDEADBEEFu);
	std::uniform_int_distribution<s16> dist(INT16_MIN, INT16_MAX);

	for (int pattern = 0; pattern < 3; pattern++)
	{
		for (int ch = 0; ch < 2; ch++)
		{
			for (int i = 0; i < 128; i++)
			{
				if (pattern == 0)
					core->RevbUpBuf[ch][i] = dist(rng);
				else if (pattern == 1)
					core->RevbUpBuf[ch][i] = (i & 1) ? INT16_MAX : INT16_MIN;
				else
					core->RevbUpBuf[ch][i] = (i & 2) ? INT16_MAX : INT16_MIN;
			}
		}

		for (u32 pos = 0; pos < 64; pos++)
		{
			core->RevbSampleBufPos = pos;
			const int index = static_cast<int>((pos - 39) & 63);
			const StereoOut32 neon = SPU2MixKernels::ReverbUpsampleNeon(
				core->RevbUpBuf[0], core->RevbUpBuf[1], index, kUpCoefs.data());
			const StereoOut32 sse = isa_native::ReverbUpsample_sse(*core);
			const StereoOut32 ship = isa_native::ReverbUpsample(*core);
			EXPECT_EQ(neon.Left, sse.Left) << "pattern=" << pattern << " pos=" << pos;
			EXPECT_EQ(neon.Right, sse.Right) << "pattern=" << pattern << " pos=" << pos;
			EXPECT_EQ(ship.Left, sse.Left) << "pattern=" << pattern << " pos=" << pos;
			EXPECT_EQ(ship.Right, sse.Right) << "pattern=" << pattern << " pos=" << pos;
		}
	}
#endif
}
