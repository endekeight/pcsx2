// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/Renderers/HW/GSBurstMemoStats.h"

#include <gtest/gtest.h>

namespace
{
	struct PacketFixture
	{
		GSLocalMemory memory;
		GSDrawingContext ctx{};
		GSDrawingEnvironment env{};
		GSVertex verts[2]{};
		u16 idx[2]{0, 1};

		PacketFixture()
		{
			ctx.Reset();
			env.Reset();
			env.PRIM.TME = 1;
			ctx.TEX0.PSM = PSMCT32;
			verts[0].XYZ.U32[0] = 0x00100010u;
			verts[1].XYZ.U32[0] = 0x00200020u;
			verts[0].RGBAQ.U32[0] = 0x80808080u;
			verts[1].RGBAQ.U32[0] = 0x80808080u;
		}

		u64 Hash(u32 nverts = 2, u32 nindex = 2) const
		{
			return GSBurstMemoStats::PacketHash(ctx, env, verts, nverts, idx, nindex);
		}
	};
} // namespace

TEST(BurstMemoStats, ConsecutiveIdenticalBurstsRepeat)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(101, 201, 301, 100, true);
	counter.AddCopy(102, 202, 302, 200, true);
	counter.EndFrame(false);

	auto c = counter.GetCounters();
	EXPECT_EQ(c.bursts, 1u);
	EXPECT_EQ(c.repeat_bursts, 0u);
	EXPECT_EQ(c.repeat_ns, 0u);
	EXPECT_EQ(c.strict_bursts, 0u);
	EXPECT_EQ(c.strict_ns, 0u);

	counter.AddCopy(101, 201, 301, 150, true);
	counter.AddCopy(102, 202, 302, 250, true);
	counter.EndFrame(false);

	c = counter.GetCounters();
	EXPECT_EQ(c.copies, 4u);
	EXPECT_EQ(c.sw_ns, 700u);
	EXPECT_EQ(c.bursts, 2u);
	EXPECT_EQ(c.repeat_bursts, 1u);
	EXPECT_EQ(c.repeat_ns, 400u);
	EXPECT_EQ(c.strict_bursts, 1u);
	EXPECT_EQ(c.strict_ns, 400u);
	EXPECT_EQ(c.prefix_copies, 2u);
	EXPECT_EQ(c.prefix_ns, 400u);
}

TEST(BurstMemoStats, BurstSeenFourFramesAgoRepeats)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(10, 20, 30, 100, true);
	counter.EndFrame(false);

	for (int f = 1; f <= 3; f++)
	{
		counter.AddCopy(900 + static_cast<u64>(f), 20, 30, 50, true);
		counter.EndFrame(false);
	}

	counter.AddCopy(10, 20, 30, 120, true);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.bursts, 5u);
	EXPECT_EQ(c.repeat_bursts, 1u);
	EXPECT_EQ(c.repeat_ns, 120u);
}

TEST(BurstMemoStats, BurstSeenFiveFramesAgoExpires)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(10, 20, 30, 100, true);
	counter.EndFrame(false);

	for (int f = 1; f <= 4; f++)
	{
		counter.AddCopy(900 + static_cast<u64>(f), 20, 30, 50, true);
		counter.EndFrame(false);
	}

	counter.AddCopy(10, 20, 30, 120, true);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.bursts, 6u);
	EXPECT_EQ(c.repeat_bursts, 0u);
	EXPECT_EQ(c.repeat_ns, 0u);
}

TEST(BurstMemoStats, IdleAndEmptyFramesDoNotAgeHistory)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(10, 20, 30, 100, true);
	counter.EndFrame(false);

	for (int i = 0; i < 10; i++)
		counter.EndFrame(true);
	for (int i = 0; i < 10; i++)
		counter.EndFrame(false);

	for (int f = 1; f <= 3; f++)
	{
		counter.AddCopy(800 + static_cast<u64>(f), 20, 30, 50, true);
		counter.EndFrame(false);
	}

	counter.AddCopy(10, 20, 30, 130, true);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.repeat_bursts, 1u);
	EXPECT_EQ(c.repeat_ns, 130u);
}

TEST(BurstMemoStats, ReorderedDrawsDoNotRepeat)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(1, 10, 100, 50, true);
	counter.AddCopy(2, 20, 200, 60, true);
	counter.EndFrame(false);

	counter.AddCopy(2, 20, 200, 70, true);
	counter.AddCopy(1, 10, 100, 80, true);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.bursts, 2u);
	EXPECT_EQ(c.repeat_bursts, 0u);
	EXPECT_EQ(c.prefix_copies, 0u);
}

TEST(BurstMemoStats, PartialPrefixMatchCountsTwoPrefixCopiesOnly)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(1, 10, 100, 50, true);
	counter.AddCopy(2, 20, 200, 60, true);
	counter.AddCopy(3, 30, 300, 70, true);
	counter.EndFrame(false);

	counter.AddCopy(1, 10, 100, 110, true);
	counter.AddCopy(2, 20, 200, 220, true);
	counter.AddCopy(4, 40, 400, 330, true);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.bursts, 2u);
	EXPECT_EQ(c.repeat_bursts, 0u);
	EXPECT_EQ(c.prefix_copies, 2u);
	EXPECT_EQ(c.prefix_ns, 330u);
}

TEST(BurstMemoStats, DifferentPreHashBreaksStrictOnly)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(1, 2, 10, 100, true);
	counter.EndFrame(false);

	counter.AddCopy(1, 2, 20, 150, true);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.repeat_bursts, 1u);
	EXPECT_EQ(c.repeat_ns, 150u);
	EXPECT_EQ(c.strict_bursts, 0u);
	EXPECT_EQ(c.strict_ns, 0u);
}

TEST(BurstMemoStats, UnhashedBurstNeverRepeatsOrEntersHistory)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(1, 2, 3, 100, false);
	counter.EndFrame(false);

	counter.AddCopy(1, 2, 3, 150, true);
	counter.EndFrame(false);

	counter.AddCopy(1, 2, 3, 200, false);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.bursts, 3u);
	EXPECT_EQ(c.repeat_bursts, 0u);
	EXPECT_EQ(c.strict_bursts, 0u);
	EXPECT_EQ(c.prefix_copies, 0u);
}

TEST(BurstMemoStats, SameBurstTwiceInOneFrameRepeats)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(1, 2, 3, 100, true);
	counter.EndBurst();
	counter.AddCopy(1, 2, 3, 250, true);
	counter.EndBurst();
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.bursts, 2u);
	EXPECT_EQ(c.repeat_bursts, 1u);
	EXPECT_EQ(c.repeat_ns, 250u);
	EXPECT_EQ(c.strict_bursts, 1u);
	EXPECT_EQ(c.strict_ns, 250u);
	EXPECT_EQ(c.prefix_copies, 1u);
	EXPECT_EQ(c.prefix_ns, 250u);
}

TEST(BurstMemoStats, EndBurstNoOpWhenClosedAndResetCountersKeepsHistory)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.EndBurst();
	EXPECT_EQ(counter.GetCounters().bursts, 0u);

	counter.AddCopy(1, 2, 3, 100, true);
	counter.EndFrame(false);

	counter.ResetCounters();
	EXPECT_EQ(counter.GetCounters().bursts, 0u);
	EXPECT_EQ(counter.GetCounters().copies, 0u);

	counter.AddCopy(1, 2, 3, 175, true);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.bursts, 1u);
	EXPECT_EQ(c.repeat_bursts, 1u);
	EXPECT_EQ(c.repeat_ns, 175u);
}

TEST(BurstMemoStats, PacketHashIgnoresMaskedOutFields)
{
	PacketFixture f;
	const u64 base = f.Hash();

	{
		PacketFixture m = f;
		m.ctx.ZBUF.U64 ^= 0x1234u;
		m.verts[0].XYZ.Z ^= 0x5678u;
		EXPECT_EQ(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.ctx.ALPHA.U64 ^= 0x1234u;
		m.env.PABE.U64 ^= 1u;
		EXPECT_EQ(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.ctx.TEX0.CBP ^= 0x3Fu;
		m.ctx.TEX0.CPSM = PSMCT16;
		m.ctx.TEX0.CSM = 1;
		m.ctx.TEX0.CSA = 5;
		m.ctx.TEX0.CLD = 1;
		EXPECT_EQ(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.verts[0].UV ^= 0x11223344u;
		EXPECT_EQ(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.verts[0].FOG ^= 0x55u;
		m.env.FOGCOL.U64 ^= 0x112233u;
		EXPECT_EQ(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.env.DIMX.U64 ^= 0x12345678u;
		EXPECT_EQ(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.env.TEXA.U64 ^= 0x1234u;
		EXPECT_EQ(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.env.PRIM.U64 ^= (u64{1} << 9);
		EXPECT_EQ(m.Hash(), base);
	}
	{
		PacketFixture fst = f;
		fst.env.PRIM.FST = 1;
		const u64 fst_base = fst.Hash();
		fst.verts[0].ST.S = 1.5f;
		fst.verts[0].ST.T = 2.5f;
		fst.verts[0].RGBAQ.Q = 3.5f;
		EXPECT_EQ(fst.Hash(), fst_base);
	}
	{
		PacketFixture notme = f;
		notme.env.PRIM.TME = 0;
		const u64 notme_base = notme.Hash();
		notme.ctx.TEX0.U64 ^= 0x123456u;
		notme.ctx.TEX1.U64 ^= 0x1234u;
		notme.ctx.CLAMP.U64 ^= 0x1234u;
		notme.ctx.MIPTBP1.U64 ^= 0x1234u;
		notme.ctx.MIPTBP2.U64 ^= 0x1234u;
		notme.env.TEXCLUT.U64 ^= 0x1234u;
		notme.env.TEXA.U64 ^= 0x1234u;
		notme.verts[0].ST.S = 2.0f;
		notme.verts[0].RGBAQ.Q = 4.0f;
		notme.verts[0].UV ^= 0x5555u;
		EXPECT_EQ(notme.Hash(), notme_base);
	}
	{
		PacketFixture pal = f;
		pal.ctx.TEX0.PSM = PSMT8;
		pal.ctx.TEX0.CSM = 0;
		const u64 pal_base = pal.Hash();
		pal.env.TEXCLUT.U64 ^= 0x1234u;
		EXPECT_EQ(pal.Hash(), pal_base);
	}
}

TEST(BurstMemoStats, PacketHashDetectsEnabledConditionalFields)
{
	{
		PacketFixture f;
		f.ctx.TEST.ZTE = 1;
		const u64 base = f.Hash();
		f.ctx.ZBUF.U64 ^= 1u;
		EXPECT_NE(f.Hash(), base);
		f.ctx.ZBUF.U64 ^= 1u;
		f.verts[0].XYZ.Z ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		PacketFixture f;
		f.env.PRIM.ABE = 1;
		const u64 base = f.Hash();
		f.ctx.ALPHA.U64 ^= 1u;
		EXPECT_NE(f.Hash(), base);
		f.ctx.ALPHA.U64 ^= 1u;
		f.env.PABE.U64 ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		PacketFixture f;
		f.ctx.TEX0.PSM = PSMT8;
		f.ctx.TEX0.CSM = 1;
		const u64 base = f.Hash();
		f.ctx.TEX0.CBP ^= 1u;
		EXPECT_NE(f.Hash(), base);
		f.ctx.TEX0.CBP ^= 1u;
		f.env.TEXCLUT.U64 ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		PacketFixture f;
		f.env.PRIM.FST = 1;
		const u64 base = f.Hash();
		f.verts[0].UV ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		PacketFixture f;
		f.env.PRIM.FST = 0;
		const u64 base = f.Hash();
		f.verts[0].ST.S = 1.25f;
		EXPECT_NE(f.Hash(), base);
		f.verts[0].ST.S = 0.0f;
		f.verts[0].RGBAQ.Q = 2.0f;
		EXPECT_NE(f.Hash(), base);
	}
	{
		PacketFixture f;
		f.env.PRIM.FGE = 1;
		const u64 base = f.Hash();
		f.env.FOGCOL.U64 ^= 1u;
		EXPECT_NE(f.Hash(), base);
		f.env.FOGCOL.U64 ^= 1u;
		f.verts[0].FOG ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		PacketFixture f;
		f.env.DTHE.DTHE = 1;
		const u64 base = f.Hash();
		f.env.DIMX.U64 ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		PacketFixture f;
		f.ctx.TEX0.PSM = PSMCT16;
		const u64 base = f.Hash();
		f.env.TEXA.U64 ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		PacketFixture f;
		f.ctx.TEX0.PSM = PSMCT24;
		const u64 base = f.Hash();
		f.env.TEXA.U64 ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		PacketFixture f;
		f.ctx.TEX0.PSM = PSMT8;
		f.ctx.TEX0.CPSM = PSMCT16;
		const u64 base = f.Hash();
		f.env.TEXA.U64 ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
}

TEST(BurstMemoStats, PacketHashDetectsAlwaysComparedFields)
{
	PacketFixture f;
	const u64 base = f.Hash();

	{
		PacketFixture m = f;
		m.ctx.FRAME.U64 ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.ctx.XYOFFSET.U64 ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.ctx.SCISSOR.U64 ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.ctx.TEST.U64 ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.ctx.FBA.U64 ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.env.SCANMSK.U64 ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.env.COLCLAMP.U64 ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.verts[0].XYZ.U32[0] ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.verts[0].RGBAQ.U32[0] ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	{
		PacketFixture m = f;
		m.idx[0] ^= 1u;
		EXPECT_NE(m.Hash(), base);
	}
	EXPECT_NE(f.Hash(1, 2), base);
	EXPECT_NE(f.Hash(2, 1), base);
}
