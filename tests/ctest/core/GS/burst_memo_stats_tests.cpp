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

namespace
{
	struct LoosePacketFixture
	{
		GSLocalMemory memory;
		GSDrawingContext ctx{};
		GSDrawingEnvironment env{};
		GSVertex verts[3]{};
		u16 idx[2]{0, 1};
		GSVector4i box{0, 0, 32, 32};
		bool sprite = true;
		bool linear = false;
		bool mipmap = false;

		LoosePacketFixture()
		{
			ctx.Reset();
			env.Reset();
			env.PRIM.PRIM = GS_SPRITE;
			env.PRIM.TME = 1;
			env.PRIM.FST = 1;
			ctx.TEX0.PSM = PSMCT32;
			ctx.TEX0.TW = 5;
			ctx.TEX0.TH = 5;
			ctx.TEX0.TCC = 1;
			ctx.TEX0.TFX = TFX_MODULATE;
			verts[0].XYZ.X = 0x0100u;
			verts[0].XYZ.Y = 0x0100u;
			verts[1].XYZ.X = 0x0300u;
			verts[1].XYZ.Y = 0x0300u;
			verts[0].RGBAQ.U32[0] = 0x80808080u;
			verts[1].RGBAQ.U32[0] = 0x80808080u;
			verts[0].UV = 0x00100010u;
			verts[1].UV = 0x02100210u;
		}

		u64 Hash(u32 nindex = 2) const
		{
			return GSBurstMemoStats::LoosePacketHash(ctx, env, verts, idx, nindex, box, sprite, linear, mipmap);
		}
	};
} // namespace

TEST(BurstMemoStats, LoosePacketHashIgnoresUnusedInputs)
{
	{
		LoosePacketFixture f;
		f.sprite = true;
		f.env.PRIM.FST = 0;
		f.env.PRIM.FGE = 1;
		f.ctx.TEST.ZTE = 1;
		f.ctx.ZBUF.PSM = PSMZ32;
		const u64 base = f.Hash();
		f.verts[0].RGBAQ.U32[0] ^= 0x11223344u;
		f.verts[0].XYZ.Z ^= 0x12345678u;
		f.verts[0].FOG ^= 0xAAu;
		f.verts[0].RGBAQ.Q = 3.25f;
		EXPECT_EQ(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		f.ctx.TEST.ATE = 1;
		f.ctx.TEST.DATE = 1;
		f.ctx.TEST.ZTE = 1;
		f.env.PRIM.ABE = 1;
		f.env.PRIM.FGE = 1;
		f.env.DTHE.DTHE = 1;
		f.mipmap = true;
		const u64 base = f.Hash();

		f.ctx.FRAME._PAD1 ^= 0x7Fu;
		f.ctx.FRAME._PAD2 ^= 0x3u;
		f.ctx.FRAME._PAD3 ^= 0x3u;
		f.ctx.TEST._PAD1 ^= 0x1FFFu;
		f.ctx.TEST._PAD2 ^= 0xFFFFFFFFu;
		f.ctx.FBA._PAD1 ^= 0x7FFFFFFFu;
		f.ctx.FBA._PAD2 ^= 0xFFFFFFFFu;
		f.env.SCANMSK._PAD1 ^= 0x3FFFFFFFu;
		f.env.SCANMSK._PAD2 ^= 0xFFFFFFFFu;
		f.env.COLCLAMP._PAD1 ^= 0x7FFFFFFFu;
		f.env.COLCLAMP._PAD2 ^= 0xFFFFFFFFu;
		f.env.DTHE._PAD1 ^= 0x7FFFFFFFu;
		f.env.DTHE._PAD2 ^= 0xFFFFFFFFu;
		f.env.DIMX.U64 ^= 0x8888888888888888ULL;
		f.env.PRIM.CTXT ^= 1u;
		f.env.PRIM.FIX ^= 1u;
		f.env.PRIM._PAD1 ^= 0x1FFFFFu;
		f.env.PRIM._PAD2 ^= 0xFFFFFFFFu;
		f.ctx.CLAMP._PAD1 ^= 0xFFu;
		f.ctx.CLAMP._PAD2 ^= 0x3u;
		f.ctx.CLAMP._PAD3 ^= 0xFFFFFu;
		f.ctx.ALPHA._PAD1 ^= 0xFFFFFFu;
		f.ctx.ALPHA._PAD2[0] ^= 0xFFu;
		f.env.PABE._PAD1 ^= 0x7FFFFFFFu;
		f.env.PABE._PAD2 ^= 0xFFFFFFFFu;
		f.env.FOGCOL.U64 ^= 0xFFFFFFFFFF000000ULL;
		f.ctx.ZBUF._PAD1 ^= 0x7FFFu;
		f.ctx.ZBUF._PAD2 ^= 0x3u;
		f.ctx.ZBUF._PAD3 ^= 0x7FFFFFFFu;
		f.ctx.TEX1._PAD1 ^= 1u;
		f.ctx.TEX1.MTBA ^= 1u;
		f.ctx.TEX1._PAD2 ^= 0x1FFu;
		f.ctx.TEX1._PAD3 ^= 0x7FFu;
		f.ctx.TEX1._PAD4 ^= 0xFFFFFu;
		f.ctx.MIPTBP1._PAD ^= 0xFu;
		f.ctx.MIPTBP2._PAD ^= 0xFu;
		f.verts[1].UV ^= 0xC000C000u;
		f.ctx.XYOFFSET.OFX ^= 0x00010000u;
		f.ctx.XYOFFSET.OFY ^= 0x00020000u;
		EXPECT_EQ(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		f.mipmap = false;
		const u64 base = f.Hash();
		f.ctx.MIPTBP1.TBP1 ^= 0x123u;
		f.ctx.MIPTBP2.TBP4 ^= 0x456u;
		f.ctx.TEX1.K ^= 0x12;
		f.ctx.TEX1.MXL ^= 3u;
		EXPECT_EQ(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		const u64 base = f.Hash();
		f.ctx.TEX0.TBP0 ^= 0x123u;
		f.ctx.TEX0.CBP ^= 0x456u;
		f.ctx.TEX0.TBW ^= 2u;
		f.ctx.TEX0.PSM = PSMT8;
		f.ctx.TEX0.CPSM = PSMCT16;
		f.ctx.TEX0.CSM = 1u;
		f.ctx.TEX0.CSA ^= 3u;
		f.ctx.TEX0.CLD ^= 1u;
		f.env.TEXA.U64 ^= 0x1234u;
		f.env.TEXCLUT.U64 ^= 0x5678u;
		EXPECT_EQ(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		f.ctx.TEST.ATE = 0;
		const u64 base = f.Hash();
		f.ctx.TEST.AREF ^= 0x5Au;
		f.ctx.TEST.ATST = ATST_EQUAL;
		f.ctx.TEST.AFAIL = AFAIL_FB_ONLY;
		EXPECT_EQ(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		f.env.PRIM.ABE = 1;
		f.ctx.ALPHA.C = 0;
		const u64 base = f.Hash();
		f.ctx.ALPHA.FIX ^= 0x7Fu;
		EXPECT_EQ(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		f.ctx.CLAMP.WMS = CLAMP_REPEAT;
		const u64 base = f.Hash();
		f.ctx.CLAMP.MINU ^= 0x55u;
		f.ctx.CLAMP.MAXU ^= 0xAAu;
		EXPECT_EQ(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		const u64 base = f.Hash();
		f.ctx.SCISSOR.SCAX0 ^= 0x10u;
		f.ctx.SCISSOR.SCAX1 ^= 0x20u;
		f.ctx.SCISSOR.SCAY0 ^= 0x30u;
		f.ctx.SCISSOR.SCAY1 ^= 0x40u;
		EXPECT_EQ(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		const u64 base = f.Hash();
		f.verts[0].XYZ.X += 0x10u;
		f.verts[1].XYZ.X += 0x10u;
		f.ctx.XYOFFSET.OFX += 0x10u;
		f.verts[0].XYZ.Y += 0x20u;
		f.verts[1].XYZ.Y += 0x20u;
		f.ctx.XYOFFSET.OFY += 0x20u;
		EXPECT_EQ(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		const u64 base = f.Hash(2);
		f.verts[2].XYZ.X = 0x1234u;
		f.verts[2].XYZ.Y = 0x5678u;
		f.verts[2].UV = 0x11112222u;
		f.verts[2].RGBAQ.U32[0] = 0xdeadbeefu;
		f.verts[2].XYZ.Z = 0x99999999u;
		f.verts[2].FOG = 0x77u;
		EXPECT_EQ(f.Hash(2), base);
	}
	{
		LoosePacketFixture f;
		f.ctx.TEX0.TFX = TFX_DECAL;
		f.ctx.TEX0.TCC = 1;
		const u64 base = f.Hash();
		f.verts[1].RGBAQ.U32[0] ^= 0x12345678u;
		EXPECT_EQ(f.Hash(), base);
	}
}

TEST(BurstMemoStats, LoosePacketHashDetectsRelevantChanges)
{
	{
		LoosePacketFixture f;
		f.ctx.TEX0.TFX = TFX_MODULATE;
		const u64 base = f.Hash();
		f.verts[1].RGBAQ.U32[0] ^= 0x00010000u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		const u64 base = f.Hash();
		f.verts[0].UV ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		const u64 base = f.Hash();
		f.ctx.FRAME.FBP ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		const u64 base = f.Hash();
		f.box.z += 1;
		EXPECT_NE(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		const u64 base = f.Hash();
		f.ctx.TEX0.TFX = TFX_DECAL;
		EXPECT_NE(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		f.ctx.TEST.ATE = 1;
		const u64 base = f.Hash();
		f.ctx.TEST.AREF ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		f.ctx.CLAMP.WMS = CLAMP_REGION_CLAMP;
		const u64 base = f.Hash();
		f.ctx.CLAMP.MINU ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
	{
		LoosePacketFixture f;
		f.sprite = false;
		f.ctx.TEX0.TFX = TFX_MODULATE;
		const u64 base = f.Hash();
		f.verts[0].RGBAQ.U32[0] ^= 1u;
		EXPECT_NE(f.Hash(), base);
	}
}

TEST(BurstMemoStats, LooseRepeatWhileStrictKeysDiffer)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(10, 20, 30, 100, true, 1000, 2000);
	counter.EndFrame(false);

	counter.AddCopy(11, 21, 31, 150, true, 1000, 2000);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.repeat_bursts, 0u);
	EXPECT_EQ(c.strict_bursts, 0u);
	EXPECT_EQ(c.loose_bursts, 1u);
	EXPECT_EQ(c.loose_ns, 150u);
	EXPECT_EQ(c.any_copies, 1u);
	EXPECT_EQ(c.any_ns, 150u);
	EXPECT_EQ(c.geom_copies, 1u);
	EXPECT_EQ(c.geom_ns, 150u);
}

TEST(BurstMemoStats, AnyCountsReorderedCopyThatLooseDoesNot)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(1, 2, 3, 50, true, 101, 201);
	counter.AddCopy(4, 5, 6, 60, true, 102, 202);
	counter.EndFrame(false);

	counter.AddCopy(4, 5, 6, 70, true, 102, 202);
	counter.AddCopy(1, 2, 3, 80, true, 101, 201);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.loose_bursts, 0u);
	EXPECT_EQ(c.loose_ns, 0u);
	EXPECT_EQ(c.any_copies, 2u);
	EXPECT_EQ(c.any_ns, 150u);
	EXPECT_EQ(c.geom_copies, 2u);
	EXPECT_EQ(c.geom_ns, 150u);
}

TEST(BurstMemoStats, GeomCountsCopyWhoseLooseReadChanged)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(1, 2, 3, 100, true, 500, 600);
	counter.EndFrame(false);

	counter.AddCopy(1, 2, 3, 120, true, 500, 601);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.loose_bursts, 0u);
	EXPECT_EQ(c.any_copies, 0u);
	EXPECT_EQ(c.geom_copies, 1u);
	EXPECT_EQ(c.geom_ns, 120u);
}

TEST(BurstMemoStats, LooseAnyGeomExpireAfterHistoryFrames)
{
	{
		GSBurstMemoStats::RepeatCounter counter;
		counter.AddCopy(1, 2, 3, 100, true, 500, 600);
		counter.EndFrame(false);

		for (int f = 1; f <= 3; f++)
		{
			counter.AddCopy(10 + static_cast<u64>(f), 20, 30, 50, true, 900 + static_cast<u64>(f), 800 + static_cast<u64>(f));
			counter.EndFrame(false);
		}

		counter.AddCopy(1, 2, 3, 130, true, 500, 600);
		counter.EndFrame(false);

		const auto& c = counter.GetCounters();
		EXPECT_EQ(c.loose_bursts, 1u);
		EXPECT_EQ(c.any_copies, 1u);
		EXPECT_EQ(c.geom_copies, 1u);
	}
	{
		GSBurstMemoStats::RepeatCounter counter;
		counter.AddCopy(1, 2, 3, 100, true, 500, 600);
		counter.EndFrame(false);

		for (int f = 1; f <= 4; f++)
		{
			counter.AddCopy(10 + static_cast<u64>(f), 20, 30, 50, true, 900 + static_cast<u64>(f), 800 + static_cast<u64>(f));
			counter.EndFrame(false);
		}

		counter.AddCopy(1, 2, 3, 130, true, 500, 600);
		counter.EndFrame(false);

		const auto& c = counter.GetCounters();
		EXPECT_EQ(c.loose_bursts, 0u);
		EXPECT_EQ(c.loose_ns, 0u);
		EXPECT_EQ(c.any_copies, 0u);
		EXPECT_EQ(c.any_ns, 0u);
		EXPECT_EQ(c.geom_copies, 0u);
		EXPECT_EQ(c.geom_ns, 0u);
	}
}

TEST(BurstMemoStats, OrdinalSlotsResetPerFrameOverflowAndUnhashed)
{
	GSBurstMemoStats::RepeatCounter counter;

	// 9 bursts in frame 0: slot 0..6 get 1 each, slot 7 gets burst 7 (hashed) + burst 8 (unhashed).
	counter.AddCopy(1, 2, 3, 10, true, 500, 600);
	counter.EndBurst();
	counter.AddCopy(1, 2, 3, 20, true, 500, 600); // repeats burst 0 in slot 1
	counter.EndBurst();
	for (u64 i = 2; i < 8; i++)
	{
		counter.AddCopy(10 + i, 20 + i, 30 + i, 30 + i, true, 700 + i, 800 + i);
		counter.EndBurst();
	}
	counter.AddCopy(1, 2, 3, 99, false, 500, 600); // burst 8 -> slot 7, unhashed
	counter.EndFrame(true);                        // idle frame with copies must still reset ord

	// Next frame starts back at slot 0.
	counter.AddCopy(999, 998, 997, 45, false, 500, 600);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.ord_bursts[0], 2u);
	EXPECT_EQ(c.ord_ns[0], 55u);
	EXPECT_EQ(c.ord_loose_ns[0], 0u);
	EXPECT_EQ(c.ord_any_ns[0], 0u);

	EXPECT_EQ(c.ord_bursts[1], 1u);
	EXPECT_EQ(c.ord_ns[1], 20u);
	EXPECT_EQ(c.ord_loose_ns[1], 20u);
	EXPECT_EQ(c.ord_any_ns[1], 20u);

	for (int s = 2; s < 7; s++)
	{
		EXPECT_EQ(c.ord_bursts[s], 1u);
		EXPECT_EQ(c.ord_ns[s], static_cast<u64>(30 + s));
		EXPECT_EQ(c.ord_loose_ns[s], 0u);
		EXPECT_EQ(c.ord_any_ns[s], 0u);
	}

	EXPECT_EQ(c.ord_bursts[7], 2u);
	EXPECT_EQ(c.ord_ns[7], 37u + 99u);
	EXPECT_EQ(c.ord_loose_ns[7], 0u);
	EXPECT_EQ(c.ord_any_ns[7], 0u);
	EXPECT_EQ(c.any_copies, 1u);
	EXPECT_EQ(c.geom_copies, 1u);
}

TEST(BurstMemoStats, LoosePacketHashIgnoresInactiveDepth)
{
	PacketFixture f;
	f.ctx.TEST.ZTE = 0;
	const GSVector4i box(0, 0, 16, 16);
	const u64 h_zte0 = GSBurstMemoStats::LoosePacketHash(f.ctx, f.env, f.verts, f.idx, 2, box, true, false, false);

	f.ctx.TEST.ZTE = 1;
	f.ctx.TEST.ZTST = ZTST_ALWAYS;
	f.ctx.ZBUF.ZMSK = 1;
	f.ctx.ZBUF.ZBP = 0x100;
	f.ctx.ZBUF.PSM = PSMZ32;
	f.verts[1].XYZ.Z = 0x123456;
	const u64 h_inactive = GSBurstMemoStats::LoosePacketHash(f.ctx, f.env, f.verts, f.idx, 2, box, true, false, false);
	EXPECT_EQ(h_inactive, h_zte0);

	f.verts[1].XYZ.Z = 0x654321;
	f.ctx.ZBUF.ZBP = 0x200;
	f.ctx.ZBUF.PSM = PSMZ16;
	EXPECT_EQ(GSBurstMemoStats::LoosePacketHash(f.ctx, f.env, f.verts, f.idx, 2, box, true, false, false), h_zte0);

	// With ZMSK=0, depth is active and changes in Z, ZBP, or ZBUF.PSM change the hash.
	f.ctx.ZBUF.ZMSK = 0;
	const u64 h_zmsk0 = GSBurstMemoStats::LoosePacketHash(f.ctx, f.env, f.verts, f.idx, 2, box, true, false, false);
	EXPECT_NE(h_zmsk0, h_zte0);
	f.verts[1].XYZ.Z = 0x111111;
	EXPECT_NE(GSBurstMemoStats::LoosePacketHash(f.ctx, f.env, f.verts, f.idx, 2, box, true, false, false), h_zmsk0);
	f.verts[1].XYZ.Z = 0x654321;
	f.ctx.ZBUF.ZBP = 0x300;
	EXPECT_NE(GSBurstMemoStats::LoosePacketHash(f.ctx, f.env, f.verts, f.idx, 2, box, true, false, false), h_zmsk0);
	f.ctx.ZBUF.ZBP = 0x200;
	f.ctx.ZBUF.PSM = PSMZ24;
	EXPECT_NE(GSBurstMemoStats::LoosePacketHash(f.ctx, f.env, f.verts, f.idx, 2, box, true, false, false), h_zmsk0);

	// With ZMSK=1 and ZTST != ZTST_ALWAYS, depth is active and changes in Z, ZBP, or ZBUF.PSM change the hash.
	f.ctx.ZBUF.ZMSK = 1;
	f.ctx.TEST.ZTST = ZTST_GEQUAL;
	f.ctx.ZBUF.PSM = PSMZ32;
	const u64 h_gequal = GSBurstMemoStats::LoosePacketHash(f.ctx, f.env, f.verts, f.idx, 2, box, true, false, false);
	EXPECT_NE(h_gequal, h_zte0);
	f.verts[1].XYZ.Z = 0x222222;
	EXPECT_NE(GSBurstMemoStats::LoosePacketHash(f.ctx, f.env, f.verts, f.idx, 2, box, true, false, false), h_gequal);
}

TEST(BurstMemoStats, OutputHashProperties)
{
	const GSVector4i box(10, 20, 14, 24); // 4x4
	const GSVector4i rects[1] = {GSVector4i(11, 21, 13, 23)};
	u32 pixels[16] = {};
	for (u32 i = 0; i < 16; i++)
		pixels[i] = 0x11223344u + i;

	const u32 keep_mask = 0x00ffffffu;
	const u64 base = GSBurstMemoStats::OutputHash(box, rects, 1, pixels, 4, keep_mask);

	// Uncovered pixel change keeps hash.
	u32 uncovered_pixels[16];
	std::memcpy(uncovered_pixels, pixels, sizeof(pixels));
	uncovered_pixels[0] ^= 0x00555555u;
	EXPECT_EQ(GSBurstMemoStats::OutputHash(box, rects, 1, uncovered_pixels, 4, keep_mask), base);

	// Masked-bit change keeps hash.
	u32 masked_pixels[16];
	std::memcpy(masked_pixels, pixels, sizeof(pixels));
	masked_pixels[5] ^= 0xff000000u; // covered pixel (1,1), alpha masked out
	EXPECT_EQ(GSBurstMemoStats::OutputHash(box, rects, 1, masked_pixels, 4, keep_mask), base);

	// Covered pixel change changes hash.
	u32 covered_pixels[16];
	std::memcpy(covered_pixels, pixels, sizeof(pixels));
	covered_pixels[5] ^= 0x00000001u;
	EXPECT_NE(GSBurstMemoStats::OutputHash(box, rects, 1, covered_pixels, 4, keep_mask), base);

	// Moved box (and moved rect by same offset) keeps hash.
	const GSVector4i moved_box(100, 200, 104, 204);
	const GSVector4i moved_rects[1] = {GSVector4i(101, 201, 103, 203)};
	EXPECT_EQ(GSBurstMemoStats::OutputHash(moved_box, moved_rects, 1, pixels, 4, keep_mask), base);

	// Overlapping rectangles count a pixel once.
	const GSVector4i overlap_rects[2] = {
		GSVector4i(11, 21, 13, 23),
		GSVector4i(11, 21, 13, 23),
	};
	EXPECT_EQ(GSBurstMemoStats::OutputHash(box, overlap_rects, 2, pixels, 4, keep_mask), base);

	const GSVector4i split_rects[2] = {
		GSVector4i(11, 21, 12, 23),
		GSVector4i(12, 21, 13, 23),
	};
	EXPECT_EQ(GSBurstMemoStats::OutputHash(box, split_rects, 2, pixels, 4, keep_mask), base);
}

TEST(BurstMemoStats, OutputKeepMaskFormats)
{
	GSLocalMemory mem_init;
	(void)mem_init;
	EXPECT_EQ(GSBurstMemoStats::OutputKeepMask(PSMCT32, 0x00ff0000u), 0xff00ffffu);
	EXPECT_EQ(GSBurstMemoStats::OutputKeepMask(PSMCT24, 0x00000000u), 0x00ffffffu);
	EXPECT_EQ(GSBurstMemoStats::OutputKeepMask(PSMCT16, 0x00000000u), 0xfff8f8f8u);
	EXPECT_EQ(GSBurstMemoStats::OutputKeepMask(PSMCT16, 0x80000000u), 0x00f8f8f8u);
	EXPECT_EQ(GSBurstMemoStats::OutputKeepMask(PSMCT16, 0x00f80000u), 0xff00f8f8u);
}

TEST(BurstMemoStats, OutputCountersAndUnsureMatching)
{
	GSBurstMemoStats::RepeatCounter counter;

	// Frame 0: burst of 2 copies (second is unsure).
	counter.AddCopy(1, 2, 3, 100, true, 10, 20, 1000, false);
	counter.AddCopy(4, 5, 6, 200, true, 30, 40, 2000, true);
	counter.EndFrame(false);

	auto c = counter.GetCounters();
	EXPECT_EQ(c.unsure_copies, 1u);
	EXPECT_EQ(c.unsure_ns, 200u);
	EXPECT_EQ(c.out_any_copies, 1u);
	EXPECT_EQ(c.out_any_ns, 200u);
	EXPECT_EQ(c.out_bursts, 0u);

	// Frame 1: burst of 2 copies with different loose keys, position 0 matches out_hash=1000, position 1 matches unsure.
	counter.AddCopy(7, 8, 9, 150, true, 11, 21, 1000, false);
	counter.AddCopy(10, 11, 12, 250, true, 31, 41, 9999, false);
	counter.EndFrame(false);

	c = counter.GetCounters();
	EXPECT_EQ(c.out_bursts, 1u);
	EXPECT_EQ(c.out_ns, 400u);
	EXPECT_EQ(c.out_any_copies, 3u);
	EXPECT_EQ(c.out_any_ns, 600u);
	EXPECT_EQ(c.ord_out_ns[0], 400u);
	EXPECT_EQ(c.ord_out_any_ns[0], 600u);
}

TEST(BurstMemoStats, LooseRepeatIsAlsoOutRepeatForIdenticalDraws)
{
	GSBurstMemoStats::RepeatCounter counter;

	counter.AddCopy(1, 2, 3, 100, true, 500, 600, 700, false);
	counter.EndFrame(false);

	counter.AddCopy(1, 2, 3, 150, true, 500, 600, 700, false);
	counter.EndFrame(false);

	const auto& c = counter.GetCounters();
	EXPECT_EQ(c.loose_bursts, 1u);
	EXPECT_EQ(c.out_bursts, 1u);
	EXPECT_EQ(c.loose_ns, 150u);
	EXPECT_EQ(c.out_ns, 150u);
}
